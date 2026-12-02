#include <math.h>
#include "motion.h"

#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"

static int motion_cached = -1; // -1: not read from the config yet

bool motion_enabled(void) {
	if (motion_cached < 0) {
		motion_cached = config_get_bool("ui", "animations", true) ? 1 : 0;
	}
	return motion_cached != 0;
}

void motion_set_enabled(bool on) {
	motion_cached = on ? 1 : 0;
	config_set_bool("ui", "animations", on);
	config_save();
}

// The same arithmetic as LVGL's own eases, which keep theirs static.
static int32_t bezier_path(const lv_anim_t *a, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
	if (a->duration == 0) {
		return a->end_value;
	}
	int32_t t = lv_map(a->act_time, 0, a->duration, 0, LV_BEZIER_VAL_MAX);
	int32_t step = lv_cubic_bezier(t, x1, y1, x2, y2);
	int64_t value = (int64_t)step * (a->end_value - a->start_value);
	value >>= LV_BEZIER_VAL_SHIFT;
	return (int32_t)value + a->start_value;
}

// A long, soft ease-out (an "ease-out quint"): most of the way in the first
// third, then a slow glide into place. Reads as a page with a little weight.
static int32_t page_path(const lv_anim_t *a) {
	return bezier_path(a, LV_BEZIER_VAL_FLOAT(0.22), LV_BEZIER_VAL_FLOAT(1), LV_BEZIER_VAL_FLOAT(0.36),
					   LV_BEZIER_VAL_FLOAT(1));
}

int32_t motion_path_settle(const lv_anim_t *a) {
	// Past the end by about six per cent and back: enough to be felt, not
	// enough to look like a spring.
	return bezier_path(a, LV_BEZIER_VAL_FLOAT(0.3), LV_BEZIER_VAL_FLOAT(1.25), LV_BEZIER_VAL_FLOAT(0.5),
					   LV_BEZIER_VAL_FLOAT(1));
}

// The eases of the text look (Mosaic's text menu and its player), as plain
// arithmetic on the animation's progress.
static int32_t shaped(const lv_anim_t *a, float (*shape)(float)) {
	if (a->duration == 0 || a->act_time >= (int32_t)a->duration) {
		return a->end_value;
	}
	float t = a->act_time <= 0 ? 0.0f : (float)a->act_time / (float)a->duration;
	float v = shape(t);
	return a->start_value + (int32_t)lroundf((float)(a->end_value - a->start_value) * v);
}

static float shape_exp_out(float t) { return 1.0f - (expf(6.0f * (1.0f - t)) - 1.0f) / (expf(6.0f) - 1.0f); }
static float shape_pow_out(float t) { return 1.0f - powf(1.0f - t, 1.5f); }
static float shape_pow_in(float t) { return powf(t, 1.5f); }
static float shape_cubic_out(float t) { return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }
static float shape_quad_out(float t) { return t * (2.0f - t); }
static float shape_quad_in(float t) { return t * t; }
static float shape_smooth(float t) { return t * t * (3.0f - 2.0f * t); }

int32_t motion_path_decel(const lv_anim_t *a) {
	return bezier_path(a, LV_BEZIER_VAL_FLOAT(0.1), LV_BEZIER_VAL_FLOAT(0.9), LV_BEZIER_VAL_FLOAT(0.2),
					   LV_BEZIER_VAL_FLOAT(1));
}
int32_t motion_path_exp_out(const lv_anim_t *a) { return shaped(a, shape_exp_out); }
int32_t motion_path_pow_out(const lv_anim_t *a) { return shaped(a, shape_pow_out); }
int32_t motion_path_pow_in(const lv_anim_t *a) { return shaped(a, shape_pow_in); }
int32_t motion_path_cubic_out(const lv_anim_t *a) { return shaped(a, shape_cubic_out); }
int32_t motion_path_quad_out(const lv_anim_t *a) { return shaped(a, shape_quad_out); }
int32_t motion_path_quad_in(const lv_anim_t *a) { return shaped(a, shape_quad_in); }
int32_t motion_path_smooth(const lv_anim_t *a) { return shaped(a, shape_smooth); }

// The page glide moves a picture, not the page.
//
// Moving the page itself makes LVGL draw every label, icon and tile of it again
// for each frame of the glide, which on this processor is the better part of a
// tenth of a second a frame. So the page is drawn once, into a snapshot, and
// for the glide that picture slides in on the top layer (under the status bar
// and the chevron, which are on that layer too) while the page waits off
// screen, where it costs nothing to draw. A frame of the glide is then a plain
// copy of the picture. When it lands the picture goes and the page is put back
// in its place, looking exactly as the picture did.
static lv_obj_t *glide_img;
static lv_draw_buf_t *glide_buf;
static lv_obj_t *glide_screen;

static void glide_x_cb(void *var, int32_t v) {
	lv_obj_set_x((lv_obj_t *)var, v);
	back_btn_translate(v);
}

static void glide_finish(void) {
	if (glide_img) {
		lv_anim_delete(glide_img, glide_x_cb);
		lv_obj_delete(glide_img);
		glide_img = NULL;
	}
	if (glide_buf) {
		lv_draw_buf_destroy(glide_buf);
		glide_buf = NULL;
	}
	if (glide_screen) {
		lv_obj_set_x(glide_screen, 0);
		glide_screen = NULL;
	}
	back_btn_translate(0);
}

static void glide_done_cb(lv_anim_t *a) {
	(void)a;
	glide_finish();
}

void motion_page_enter(lv_obj_t *screen, int dir) {
	glide_finish(); // a glide still running lands at once
	if (!screen || !motion_enabled() || dir == 0) {
		return;
	}

	lv_obj_update_layout(screen);
	glide_buf = lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB565);
	if (!glide_buf) {
		return; // no memory for the picture: the page simply appears
	}

	// The strip the picture uncovers shows the bottom layer; painted the page
	// colour, the page simply seems to move.
	lv_obj_t *bottom = lv_layer_bottom();
	lv_obj_set_style_bg_color(bottom, theme()->screen_bg, 0);
	lv_obj_set_style_bg_opa(bottom, LV_OPA_COVER, 0);

	int32_t from = dir > 0 ? MOTION_PAGE_SHIFT : -MOTION_PAGE_SHIFT;
	glide_img = lv_image_create(lv_layer_top());
	lv_image_set_src(glide_img, glide_buf);
	lv_obj_set_clickable(glide_img, false);
	lv_obj_move_to_index(glide_img, 0); // under the status bar and the chevron
	lv_obj_set_pos(glide_img, from, 0);
	back_btn_translate(from);

	glide_screen = screen;
	lv_obj_set_x(screen, lv_obj_get_width(screen) + MOTION_PAGE_SHIFT);

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, glide_img);
	lv_anim_set_exec_cb(&a, glide_x_cb);
	lv_anim_set_values(&a, from, 0);
	lv_anim_set_duration(&a, MOTION_PAGE_MS);
	lv_anim_set_path_cb(&a, page_path);
	lv_anim_set_completed_cb(&a, glide_done_cb);
	lv_anim_start(&a);
}

void motion_page_settle(lv_obj_t *screen) {
	(void)screen;
	glide_finish();
}
