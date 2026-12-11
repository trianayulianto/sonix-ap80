#include "tubepage.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/tubesim.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

// Exported under this name so SONIX_TEST_SCREEN=page:tube can open it.
lv_obj_t *tube_screen;

// The drawing on the hero card: a valve on a dark face plate, its filament and
// halo lit by the level of the music, and a ten-segment meter beside it.
#define HALOS 3
#define SEGMENTS 10
static lv_obj_t *halo[HALOS], *filament, *glass;
static lv_obj_t *seg[SEGMENTS];
static lv_obj_t *mode_title, *mode_sub;
static lv_timer_t *glow_timer;
static int shown_glow = -1, shown_segs = -1, shown_mode = -1;

static lv_obj_t *mode_pill[TUBESIM_MODES];
static lv_obj_t *valve_card, *valve_pill[TUBESIM_VALVES];
static lv_obj_t *kicker;
static lv_obj_t *drive_card, *drive_value, *drive_slider;
static lv_obj_t *tone_card, *tone_value, *tone_slider;
static lv_obj_t *noise_heading, *hiss_card, *hiss_value, *hiss_slider, *hum_card, *hum_value, *hum_slider;
static lv_obj_t *reset_button;

#define STEP 5
#define STEPS (100 / STEP + 1)

static const char *const mode_tags[TUBESIM_MODES] = {"tube_mode_off", "tube_mode_tube", "tube_mode_bright"};
static const char *const mode_subs[TUBESIM_MODES] = {"tube_sub_off", "tube_sub_tube", "tube_sub_bright"};

#define PLATE_BG 0x17120f
#define PLATE_BG_GRAD 0x2a1f18
#define PLATE_TEXT 0xf3e9dc
#define PLATE_TEXT_DIM 0xb8a99a
#define GLOW_TUBE 0xff8c2e
#define GLOW_BRIGHT 0x7fd8ff
#define FILAMENT_COLD 0x3a2a20
#define SEG_OFF 0x3a3029

static lv_obj_t *shape(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color, lv_opa_t opa) {
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_size(o, w, h);
	lv_obj_set_style_radius(o, radius, 0);
	lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
	lv_obj_set_style_bg_opa(o, opa, 0);
	lv_obj_set_clickable(o, false);
	lv_obj_set_scrollable(o, false);
	return o;
}

// The valve, 110 x 192, its filament centred at (55, 80).
static void draw_valve(lv_obj_t *parent) {
	static const int halo_size[HALOS] = {110, 74, 44};
	for (int i = 0; i < HALOS; i++) {
		int s = halo_size[i];
		halo[i] = shape(parent, 55 - s / 2, 80 - s / 2, s, s, LV_RADIUS_CIRCLE, GLOW_TUBE, LV_OPA_TRANSP);
	}
	shape(parent, 49, 0, 12, 14, LV_RADIUS_CIRCLE, 0xd8d0c8, LV_OPA_40); // the glass tip
	glass = shape(parent, 19, 4, 72, 148, 36, 0xffffff, 24);
	lv_obj_set_style_border_width(glass, 2, 0);
	lv_obj_set_style_border_color(glass, lv_color_hex(0xe8ddd0), 0);
	lv_obj_set_style_border_opa(glass, 110, 0);
	// A highlight down the left of the glass.
	shape(parent, 28, 22, 5, 96, 3, 0xffffff, 60);
	// Mica discs and the two plates with the filament between them.
	shape(parent, 30, 40, 50, 5, 2, 0xa9a299, LV_OPA_COVER);
	shape(parent, 30, 116, 50, 5, 2, 0xa9a299, LV_OPA_COVER);
	lv_obj_t *l = shape(parent, 34, 46, 13, 70, 2, 0x56514c, LV_OPA_COVER);
	lv_obj_t *r = shape(parent, 63, 46, 13, 70, 2, 0x56514c, LV_OPA_COVER);
	lv_obj_set_style_border_width(l, 1, 0);
	lv_obj_set_style_border_color(l, lv_color_hex(0x8a847c), 0);
	lv_obj_set_style_border_width(r, 1, 0);
	lv_obj_set_style_border_color(r, lv_color_hex(0x8a847c), 0);
	filament = shape(parent, 52, 52, 6, 58, 3, FILAMENT_COLD, LV_OPA_COVER);
	// The base and its pins.
	lv_obj_t *base = shape(parent, 23, 148, 64, 30, 8, 0x2b2622, LV_OPA_COVER);
	lv_obj_set_style_border_width(base, 1, 0);
	lv_obj_set_style_border_color(base, lv_color_hex(0x5a4e44), 0);
	for (int i = 0; i < 4; i++) shape(parent, 31 + i * 15, 177, 4, 14, 2, 0xb0a890, LV_OPA_COVER);
}

static uint32_t glow_color(int mode) { return mode == TUBESIM_BRIGHT ? GLOW_BRIGHT : GLOW_TUBE; }

static uint32_t seg_color(int i) {
	if (i >= SEGMENTS - 1) return 0xff3b30;
	if (i >= SEGMENTS - 3) return 0xff7a2e;
	return 0xffb347;
}

static void paint_glow(int mode, int glow) {
	if (glow == shown_glow && mode == shown_mode) return;
	shown_glow = glow;
	lv_color_t c = lv_color_hex(glow_color(mode));
	static const int halo_share[HALOS] = {30, 55, 90};
	for (int i = 0; i < HALOS; i++) {
		lv_obj_set_style_bg_color(halo[i], c, 0);
		lv_obj_set_style_bg_opa(halo[i], (lv_opa_t)(glow * halo_share[i] / 100), 0);
	}
	if (glow <= 0) {
		lv_obj_set_style_bg_color(filament, lv_color_hex(FILAMENT_COLD), 0);
	} else {
		// From a dull ember to the full colour, mixed towards white at the top.
		lv_color_t hot = lv_color_mix(lv_color_white(), c, (lv_opa_t)(glow / 3));
		lv_obj_set_style_bg_color(filament, lv_color_mix(hot, lv_color_hex(FILAMENT_COLD), (lv_opa_t)(55 + glow * 200 / 255)), 0);
	}
}

static void paint_segments(int lit) {
	if (lit == shown_segs) return;
	shown_segs = lit;
	for (int i = 0; i < SEGMENTS; i++) {
		lv_obj_set_style_bg_color(seg[i], lv_color_hex(i < lit ? seg_color(i) : SEG_OFF), 0);
	}
}

static void refresh(void);

static void glow_tick(lv_timer_t *t) {
	(void)t;
	int mode = tubesim_get_mode();
	if (t && mode != shown_mode) {
		// Switched from the control centre while the page is open.
		refresh();
		return;
	}
	float lvl = tubesim_level();
	int glow = 0, lit = 0;
	if (mode != TUBESIM_OFF) {
		float g = 0.55f + 0.45f * (lvl * 1.4f > 1.0f ? 1.0f : lvl * 1.4f);
		g += (float)((rand() % 9) - 4) / 160.0f; // a valve never burns quite still
		glow = (int)(g * 255.0f);
		glow = glow < 0 ? 0 : (glow > 255 ? 255 : glow);
		if (lvl > 0.0001f) {
			float db = 20.0f * log10f(lvl);
			lit = (int)((db + 36.0f) / 36.0f * SEGMENTS + 0.5f);
			lit = lit < 0 ? 0 : (lit > SEGMENTS ? SEGMENTS : lit);
		}
	}
	paint_glow(mode, glow);
	shown_mode = mode;
	paint_segments(lit);
}

static lv_obj_t *build_hero(lv_obj_t *container) {
	lv_obj_t *card = lv_obj_create(container);
	lv_obj_remove_style_all(card);
	lv_obj_set_size(card, lv_pct(100), 216);
	lv_obj_set_style_radius(card, 22, 0);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(card, lv_color_hex(PLATE_BG_GRAD), 0);
	lv_obj_set_style_bg_grad_color(card, lv_color_hex(PLATE_BG), 0);
	lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_clip_corner(card, true, 0);
	lv_obj_set_clickable(card, false);
	lv_obj_set_scrollable(card, false);

	lv_obj_t *valve = lv_obj_create(card);
	lv_obj_remove_style_all(valve);
	lv_obj_set_size(valve, 110, 192);
	lv_obj_align(valve, LV_ALIGN_LEFT_MID, 8, 0);
	lv_obj_set_clickable(valve, false);
	lv_obj_set_scrollable(valve, false);
	draw_valve(valve);

	lv_obj_t *side = lv_obj_create(card);
	lv_obj_remove_style_all(side);
	lv_obj_set_size(side, lv_pct(100), lv_pct(100));
	lv_obj_set_style_pad_left(side, 128, 0);
	lv_obj_set_style_pad_right(side, 16, 0);
	lv_obj_set_style_pad_ver(side, 22, 0);
	lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(side, 6, 0);
	lv_obj_set_clickable(side, false);
	lv_obj_set_scrollable(side, false);

	kicker = lv_label_create(side);
	lv_obj_set_style_text_font(kicker, &font_ui_18, 0);
	lv_obj_set_style_text_color(kicker, lv_color_hex(PLATE_TEXT_DIM), 0);
	lv_obj_set_style_text_letter_space(kicker, 2, 0);
	lv_label_set_text(kicker, tr("tube_kicker"));

	mode_title = lv_label_create(side);
	lv_obj_set_style_text_font(mode_title, &font_ui_32, 0);
	lv_obj_set_style_text_color(mode_title, lv_color_hex(PLATE_TEXT), 0);

	mode_sub = lv_label_create(side);
	lv_label_set_long_mode(mode_sub, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(mode_sub, lv_pct(100));
	lv_obj_set_style_text_font(mode_sub, &font_ui_20, 0);
	lv_obj_set_style_text_color(mode_sub, lv_color_hex(PLATE_TEXT_DIM), 0);
	lv_obj_set_flex_grow(mode_sub, 1);

	lv_obj_t *meter = lv_obj_create(side);
	lv_obj_remove_style_all(meter);
	lv_obj_set_size(meter, lv_pct(100), 12);
	lv_obj_set_flex_flow(meter, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(meter, 4, 0);
	lv_obj_set_clickable(meter, false);
	lv_obj_set_scrollable(meter, false);
	for (int i = 0; i < SEGMENTS; i++) {
		seg[i] = lv_obj_create(meter);
		lv_obj_remove_style_all(seg[i]);
		lv_obj_set_height(seg[i], 12);
		lv_obj_set_flex_grow(seg[i], 1);
		lv_obj_set_style_radius(seg[i], 3, 0);
		lv_obj_set_style_bg_opa(seg[i], LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(seg[i], lv_color_hex(SEG_OFF), 0);
		lv_obj_set_clickable(seg[i], false);
	}
	return card;
}

static void labels(void) {
	lv_label_set_text_fmt(drive_value, "%d %%", tubesim_get_drive());
	lv_label_set_text_fmt(tone_value, "%d %%", tubesim_get_tone());
	int h = tubesim_get_hiss(), m = tubesim_get_hum();
	if (h > 0) {
		lv_label_set_text_fmt(hiss_value, "%d %%", h);
	} else {
		lv_label_set_text(hiss_value, tr("tube_mode_off"));
	}
	if (m > 0) {
		lv_label_set_text_fmt(hum_value, "%d %%", m);
	} else {
		lv_label_set_text(hum_value, tr("tube_mode_off"));
	}
}

static void refresh(void) {
	int mode = tubesim_get_mode();
	bool on = mode != TUBESIM_OFF;
	for (int i = 0; i < TUBESIM_MODES; i++) settingsrow_pill_active(mode_pill[i], i == mode);
	int v = tubesim_get_valve();
	for (int i = 0; i < TUBESIM_VALVES; i++) settingsrow_pill_active(valve_pill[i], i == v);
	lv_obj_set_hidden(valve_card, mode != TUBESIM_TUBE);
	if (mode == TUBESIM_TUBE) {
		lv_label_set_text_fmt(kicker, "%s  %s", tubesim_valve_name(v), tubesim_valve_alias(v));
	} else {
		lv_label_set_text(kicker, tr("tube_kicker"));
	}
	lv_label_set_text(mode_title, tr(mode_tags[mode]));
	lv_label_set_text(mode_sub, tr(mode_subs[mode]));
	lv_label_set_text(settingsrow_name_label(tone_card), tr(mode == TUBESIM_BRIGHT ? "tube_tone_bright" : "tube_tone_warm"));
	lv_obj_set_hidden(drive_card, !on);
	lv_obj_set_hidden(tone_card, !on);
	lv_obj_set_hidden(noise_heading, !on);
	lv_obj_set_hidden(hiss_card, !on);
	lv_obj_set_hidden(hum_card, !on);
	lv_slider_set_value(drive_slider, tubesim_get_drive() / STEP, LV_ANIM_OFF);
	lv_slider_set_value(tone_slider, tubesim_get_tone() / STEP, LV_ANIM_OFF);
	lv_slider_set_value(hiss_slider, tubesim_get_hiss() / STEP, LV_ANIM_OFF);
	lv_slider_set_value(hum_slider, tubesim_get_hum() / STEP, LV_ANIM_OFF);
	labels();
	glow_tick(NULL);
}

static void mode_cb(lv_event_t *e) {
	tubesim_set_mode((int)(intptr_t)lv_event_get_user_data(e));
	config_save();
	refresh();
}

static void valve_cb(lv_event_t *e) {
	tubesim_set_valve((int)(intptr_t)lv_event_get_user_data(e));
	refresh();
}

static void drive_cb(lv_event_t *e) { (void)e; tubesim_set_drive(STEP * (int)lv_slider_get_value(drive_slider)); labels(); }
static void tone_cb(lv_event_t *e) { (void)e; tubesim_set_tone(STEP * (int)lv_slider_get_value(tone_slider)); labels(); }
static void hiss_cb(lv_event_t *e) { (void)e; tubesim_set_hiss(STEP * (int)lv_slider_get_value(hiss_slider)); labels(); }
static void hum_cb(lv_event_t *e) { (void)e; tubesim_set_hum(STEP * (int)lv_slider_get_value(hum_slider)); labels(); }

static void reset_action(void *user) {
	(void)user;
	tubesim_reset();
	config_save();
	refresh();
}

static void reset_cb(lv_event_t *e) {
	(void)e;
	confirm_show("tube_reset_confirm", "tube_reset_note", "reset", reset_action, NULL);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	refresh();
	lv_timer_resume(glow_timer);
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(glow_timer);
	config_save();
}

static void theme_changed(void) {
	if (tube_screen) {
		int mode = tubesim_get_mode();
		for (int i = 0; i < TUBESIM_MODES; i++) settingsrow_pill_active(mode_pill[i], i == mode);
		int v = tubesim_get_valve();
		for (int i = 0; i < TUBESIM_VALVES; i++) settingsrow_pill_active(valve_pill[i], i == v);
	}
}

void tubepage_init(gui_config_t *cfg) {
	tube_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(tube_screen, cfg, "tube_title");

	lv_obj_t *title = settingsrow_page_title(tube_screen);
	settingsrow_title_corner_slots(title, cfg, 1);
	reset_button = lv_btn_create(tube_screen);
	lv_obj_set_size(reset_button, 56, 56);
	lv_obj_set_style_bg_opa(reset_button, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(reset_button, 0, 0);
	lv_obj_set_style_shadow_width(reset_button, 0, 0);
	lv_obj_set_style_pad_all(reset_button, 0, 0);
	lv_obj_align(reset_button, LV_ALIGN_TOP_RIGHT, -cfg->padding, cfg->padding + cfg->top_bar_height);
	lv_obj_add_event_cb(reset_button, reset_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *icon = lv_image_create(reset_button);
	lv_image_set_src(icon, &icon_reset);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);

	build_hero(container);

	lv_obj_t *pills;
	settingsrow_pills(container, "tube_character", &pills);
	for (int i = 0; i < TUBESIM_MODES; i++) {
		// Three short words: one row, the pills sharing it evenly.
		mode_pill[i] = settingsrow_pill(pills, mode_tags[i], i, mode_cb);
		lv_obj_set_style_pad_hor(mode_pill[i], 4, 0);
		lv_obj_set_flex_grow(mode_pill[i], 1);
	}

	// Which valve the Tube mode models: names are type numbers, the same in
	// every language.
	lv_obj_t *vpills;
	valve_card = settingsrow_pills(container, "tube_valve", &vpills);
	for (int i = 0; i < TUBESIM_VALVES; i++) {
		valve_pill[i] = settingsrow_pill_text(vpills, tubesim_valve_name(i), i, valve_cb);
		lv_obj_set_style_pad_hor(valve_pill[i], 4, 0);
		lv_obj_set_style_text_font(lv_obj_get_child(valve_pill[i], 0), &font_ui_20, 0);
		lv_obj_set_flex_grow(valve_pill[i], 1);
	}

	drive_card = settingsrow_slider(container, "tube_drive", STEPS, &drive_value, &drive_slider, drive_cb);
	tone_card = settingsrow_slider(container, "tube_tone_warm", STEPS, &tone_value, &tone_slider, tone_cb);

	noise_heading = settingsrow_heading(container, "tube_noise");
	hiss_card = settingsrow_slider(container, "tube_hiss", STEPS, &hiss_value, &hiss_slider, hiss_cb);
	hum_card = settingsrow_slider(container, "tube_hum", STEPS, &hum_value, &hum_slider, hum_cb);

	lv_obj_t *note = lv_label_create(container);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(note, lv_pct(100));
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, &font_ui_22, 0);
	lv_label_set_text(note, tr("tube_note"));

	settingsrow_action(container, "sound_reset_defaults", reset_cb, NULL);

	glow_timer = lv_timer_create(glow_tick, 50, NULL);
	lv_timer_pause(glow_timer);
	lv_obj_add_event_cb(tube_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(tube_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	theme_register_refresh(theme_changed);

	refresh();
	switcher_attach_back_gesture(tube_screen);
}

lv_obj_t *tubepage_screen(void) { return tube_screen; }
