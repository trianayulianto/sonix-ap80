#include "fpsmeter.h"

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/system/core/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define FPS_WINDOW_MS 500
#define FPS_BUSY_FRAMES 3 // fewer frames than this in a window counts as idle

static lv_obj_t *label;
static lv_timer_t *timer;
static int enabled = -1;

static uint64_t frame_start_us;
static bool frame_rendering;
static uint32_t win_frames;
static uint64_t win_busy_us; // summed draw + push time
static uint32_t win_max_us;
static uint64_t win_first_us, win_last_us; // first frame began, last frame ended
static uint64_t flush_start_us;
static uint64_t win_flush_us; // of win_busy_us, the part spent pushing to the panel
static uint64_t win_px;		  // pixels pushed
static uint64_t render_start_us;
static uint64_t win_draw_us; // of win_busy_us, the part spent drawing (render start to first push)
static bool frame_drawn;

static uint64_t now_us(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

// REFR_START comes on every pass of the refresh timer; RENDER_START only when
// there is something to draw. A frame is timed from the one to REFR_READY.
static void refr_start_cb(lv_event_t *e) {
	(void)e;
	frame_start_us = now_us();
	frame_rendering = false;
}

static void render_start_cb(lv_event_t *e) {
	(void)e;
	frame_rendering = true;
	frame_drawn = false;
	render_start_us = now_us();
}

static void flush_start_cb(lv_event_t *e) {
	const lv_area_t *a = lv_event_get_param(e);
	if (a) {
		win_px += (uint64_t)lv_area_get_size(a);
#ifdef HOST_BUILD
		if (getenv("SONIX_FPS_AREAS")) {
			fprintf(stderr, "area %d,%d %dx%d\n", (int)a->x1, (int)a->y1, (int)lv_area_get_width(a),
					(int)lv_area_get_height(a));
		}
#endif
	}
	flush_start_us = now_us();
	if (frame_rendering && !frame_drawn) {
		frame_drawn = true;
		win_draw_us += flush_start_us - render_start_us;
	}
}

static void flush_finish_cb(lv_event_t *e) {
	(void)e;
	win_flush_us += now_us() - flush_start_us;
}

static void refr_ready_cb(lv_event_t *e) {
	(void)e;
	if (!frame_rendering) {
		return;
	}
	frame_rendering = false;
	uint64_t end = now_us();
	uint32_t took = (uint32_t)(end - frame_start_us);
	if (win_frames == 0) {
		win_first_us = frame_start_us;
	}
	win_last_us = end;
	win_frames++;
	win_busy_us += took;
	if (took > win_max_us) {
		win_max_us = took;
	}
}

static void window_cb(lv_timer_t *t) {
	(void)t;
	if (win_frames >= FPS_BUSY_FRAMES) {
		// Over the stretch that actually moved, not the whole window: an
		// animation shorter than the window would otherwise read as slow.
		uint64_t span = win_last_us > win_first_us ? win_last_us - win_first_us : 1;
		uint32_t fps = (uint32_t)((uint64_t)win_frames * 1000000u / span);
		uint32_t avg_ms10 = (uint32_t)(win_busy_us / win_frames / 100u); // tenths of a ms
		uint32_t flush_ms10 = (uint32_t)(win_flush_us / win_frames / 100u);
		uint32_t kpx = (uint32_t)(win_px / win_frames / 1000u);
		uint32_t draw_us = (uint32_t)(win_draw_us / win_frames);
		char text[80];
		snprintf(text, sizeof(text), "%u FPS  %u.%u ms (panel %u.%u)  max %u  %uk px", fps, avg_ms10 / 10,
				 avg_ms10 % 10, flush_ms10 / 10, flush_ms10 % 10, win_max_us / 1000u, kpx);
		lv_label_set_text(label, text);
		lv_obj_set_style_text_opa(label, LV_OPA_COVER, 0);
		fprintf(stderr,
				"perf: %u fps, %u.%u ms a frame (draw %u us, panel %u.%u), max %u ms, %u frames, %uk px a frame\n", fps,
				avg_ms10 / 10, avg_ms10 % 10, draw_us, flush_ms10 / 10, flush_ms10 % 10,
				win_max_us / 1000u, win_frames, kpx);
	} else if (lv_obj_get_style_text_opa(label, 0) == LV_OPA_COVER && win_frames == 0) {
		lv_obj_set_style_text_opa(label, LV_OPA_60, 0);
	}
	// The label's own redraw is a frame too; it is not counted against the next
	// window as movement, since one or two frames read as idle.
	win_frames = 0;
	win_busy_us = 0;
	win_max_us = 0;
	win_flush_us = 0;
	win_px = 0;
	win_draw_us = 0;
}

bool fpsmeter_enabled(void) {
	if (enabled < 0) {
		enabled = config_get_bool("ui", "fps_meter", false) ? 1 : 0;
	}
	return enabled != 0;
}

static void apply(void) {
	bool on = fpsmeter_enabled();
	lv_obj_set_hidden(label, !on);
	if (on) {
		win_frames = 0;
		win_busy_us = 0;
		win_max_us = 0;
		lv_timer_resume(timer);
	} else {
		lv_timer_pause(timer);
	}
}

void fpsmeter_set_enabled(bool on) {
	enabled = on ? 1 : 0;
	config_set_bool("ui", "fps_meter", on);
	config_save();
	if (label) {
		apply();
	}
}

void fpsmeter_init(void) {
	if (label) {
		return;
	}
	label = lv_label_create(lv_layer_sys());
	lv_label_set_text(label, "-- FPS");
	lv_obj_set_style_text_font(label, &font_ui_14, 0);
	lv_obj_set_style_text_color(label, lv_color_make(0x7C, 0xFF, 0x6B), 0);
	lv_obj_set_style_bg_color(label, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(label, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_hor(label, 6, 0);
	lv_obj_set_style_pad_ver(label, 2, 0);
	lv_obj_align(label, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	lv_obj_set_clickable(label, false);

	lv_display_t *disp = lv_display_get_default();
	lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, NULL);
	lv_display_add_event_cb(disp, render_start_cb, LV_EVENT_RENDER_START, NULL);
	lv_display_add_event_cb(disp, refr_ready_cb, LV_EVENT_REFR_READY, NULL);
	lv_display_add_event_cb(disp, flush_start_cb, LV_EVENT_FLUSH_START, NULL);
	lv_display_add_event_cb(disp, flush_finish_cb, LV_EVENT_FLUSH_FINISH, NULL);

	timer = lv_timer_create(window_cb, FPS_WINDOW_MS, NULL);
	apply();
}
