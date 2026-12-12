#include "ratingcard.h"

#include <stdint.h>
#include <stdio.h>

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"

#define CARD_W 400
#define STAR_BTN 60
#define BUTTON_H 60

// Built on first use and kept, like the confirm card.
static lv_obj_t *veil;
static lv_obj_t *card;
static lv_obj_t *title_label;
static lv_obj_t *star_btn[LIBRARY_RATING_MAX];
static lv_obj_t *star_icon[LIBRARY_RATING_MAX];
static lv_obj_t *done_btn;
static lv_obj_t *done_label;

static char track_path[1024];
static int stars_now;

static void paint(void) {
	for (int i = 0; i < LIBRARY_RATING_MAX; i++) {
		bool lit = i < stars_now;
		lv_image_set_src(star_icon[i], lit ? &icon_star_filled : &icon_star);
		lv_obj_set_style_image_recolor(star_icon[i], lit ? theme()->accent : theme()->text_secondary, 0);
		lv_obj_set_style_image_recolor_opa(star_icon[i], LV_OPA_COVER, 0);
	}
	lv_obj_set_style_bg_color(done_btn, theme()->accent, 0);
}

static void close_card(void) {
	if (veil) {
		lv_obj_set_hidden(veil, true);
	}
}

static void star_cb(lv_event_t *e) {
	int n = (int)(intptr_t)lv_event_get_user_data(e);
	stars_now = n == stars_now ? 0 : n;
	library_rating_set(track_path, stars_now);
	paint();
	medialist_ratings_changed();
}

static void done_cb(lv_event_t *e) {
	(void)e;
	close_card();
}

// A tap beside the card closes it: nothing is left to confirm, every star was
// saved the moment it was tapped.
static void veil_cb(lv_event_t *e) {
	if (lv_event_get_target(e) == veil) {
		close_card();
	}
}

static void build(void) {
	lv_display_t *disp = lv_display_get_default();
	int screen_w = disp ? lv_display_get_horizontal_resolution(disp) : 360;

	veil = lv_obj_create(lv_layer_top());
	lv_obj_set_size(veil, lv_pct(100), lv_pct(100));
	lv_obj_set_pos(veil, 0, 0);
	lv_obj_set_style_bg_color(veil, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(veil, LV_OPA_60, 0);
	lv_obj_set_style_border_width(veil, 0, 0);
	lv_obj_set_style_radius(veil, 0, 0);
	lv_obj_set_style_pad_all(veil, 0, 0);
	lv_obj_set_scrollable(veil, false);
	lv_obj_add_event_cb(veil, veil_cb, LV_EVENT_CLICKED, NULL);

	card = lv_obj_create(veil);
	lv_obj_set_width(card, CARD_W < screen_w - 40 ? CARD_W : screen_w - 40);
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_center(card);
	lv_obj_add_style(card, &theme_style_card, 0);
	lv_obj_set_style_radius(card, 18, 0);
	lv_obj_set_style_border_width(card, 0, 0);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 20, 0);
	lv_obj_set_style_pad_gap(card, 14, 0);
	lv_obj_set_scrollable(card, false);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	title_label = lv_label_create(card);
	lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
	lv_obj_set_width(title_label, lv_pct(100));
	lv_obj_add_style(title_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(title_label, &font_ui_24, 0);
	lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);

	lv_obj_t *row = lv_obj_create(card);
	lv_obj_set_width(row, lv_pct(100));
	lv_obj_set_height(row, STAR_BTN);
	lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_pad_all(row, 0, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	for (int i = 0; i < LIBRARY_RATING_MAX; i++) {
		lv_obj_t *btn = lv_btn_create(row);
		lv_obj_set_size(btn, STAR_BTN, STAR_BTN);
		lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
		lv_obj_set_style_border_width(btn, 0, 0);
		lv_obj_set_style_shadow_width(btn, 0, 0);
		lv_obj_set_style_pad_all(btn, 0, 0);
		lv_obj_add_event_cb(btn, star_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(i + 1));
		lv_obj_t *icon = lv_image_create(btn);
		lv_image_set_scale(icon, 384); // 32 px drawn at 48
		lv_obj_center(icon);
		star_btn[i] = btn;
		star_icon[i] = icon;
	}

	done_btn = lv_btn_create(card);
	lv_obj_set_size(done_btn, lv_pct(100), BUTTON_H);
	lv_obj_set_style_radius(done_btn, 12, 0);
	lv_obj_set_style_border_width(done_btn, 0, 0);
	lv_obj_set_style_shadow_width(done_btn, 0, 0);
	lv_obj_set_style_bg_opa(done_btn, LV_OPA_COVER, 0);
	lv_obj_add_event_cb(done_btn, done_cb, LV_EVENT_CLICKED, NULL);
	done_label = lv_label_create(done_btn);
	lv_obj_set_style_text_font(done_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(done_label, lv_color_white(), 0);
	lv_obj_center(done_label);
}

void ratingcard_show(const char *path, const char *title) {
	if (!path || !path[0]) {
		return;
	}
	if (!veil) {
		build();
	}
	snprintf(track_path, sizeof(track_path), "%s", path);
	stars_now = library_rating(track_path);
	lv_label_set_text(title_label, title && title[0] ? title : tr("rating_title"));
	lv_label_set_text(done_label, tr("done"));
	paint();
	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
}
