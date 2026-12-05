#include "streampage_search.h"

#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

// The x shows only when there is something to clear.
static void refresh_clear(streampage_search_t *s) {
	if (!s->clear_btn) {
		return;
	}
	const char *text = lv_textarea_get_text(s->field);
	lv_obj_set_hidden(s->clear_btn, !(text && text[0]));
}

static void field_changed_cb(lv_event_t *e) {
	refresh_clear(lv_event_get_user_data(e));
}

static void clear_cb(lv_event_t *e) {
	streampage_search_t *s = lv_event_get_user_data(e);
	lv_textarea_set_text(s->field, "");
	keyboard_reset(s->keyboard);
	lv_obj_add_state(s->field, LV_STATE_FOCUSED);
	lv_obj_send_event(s->field, LV_EVENT_FOCUSED, NULL);
	refresh_clear(s);
}

static void accept_cb(lv_event_t *e) {
	streampage_search_t *s = lv_event_get_user_data(e);
	const char *text = lv_textarea_get_text(s->field);
	if (!text || !*text) {
		return;
	}
	s->ops->submit(s->ops->user, s->kind, text);
}

void streampage_search_paint_pills(streampage_search_t *s) {
	for (int i = 0; i < s->kind_count; i++) {
		bool on = i == s->kind;
		lv_obj_set_style_bg_color(s->pills[i], on ? theme()->accent : theme()->surface_pressed, 0);
		lv_obj_set_style_text_color(lv_obj_get_child(s->pills[i], 0),
									on ? lv_color_white() : theme()->text_primary, 0);
	}
}

void streampage_search_choose_kind(streampage_search_t *s, int kind) {
	if (kind < 0 || kind >= s->kind_count) {
		return;
	}
	s->kind = kind;
	streampage_search_paint_pills(s);
}

void streampage_search_build(streampage_search_t *s, gui_config_t *cfg, const streampage_search_ops_t *ops) {
	memset(s, 0, sizeof(*s));
	s->ops = ops;
	s->kind_count = ops->kind_count;
	s->screen = lv_obj_create(NULL);
	lv_obj_add_style(s->screen, &theme_style_screen, 0);

	settingsrow_title(s->screen, cfg, ops->title_key);
	int top = settingsrow_content_top(cfg);

	s->field = lv_textarea_create(s->screen);
	lv_textarea_set_one_line(s->field, true);
	lv_textarea_set_placeholder_text(s->field, tr("artist_album_or_track"));
	lv_obj_set_size(s->field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(s->field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(s->field, LV_ALIGN_TOP_LEFT, cfg->padding, top);
	lv_obj_add_style(s->field, &theme_style_card, 0);
	lv_obj_set_style_radius(s->field, 12, 0);
	lv_obj_set_style_border_width(s->field, 0, 0);
	lv_obj_set_style_shadow_width(s->field, 0, 0);
	lv_obj_set_style_pad_all(s->field, 14, 0);
	lv_obj_set_style_text_font(s->field, &font_ui_24, 0);
	keyboard_style_caret(s->field);
	lv_obj_add_event_cb(s->field, field_changed_cb, LV_EVENT_VALUE_CHANGED, s);

	// The x on the right edge of the field, as in the local search: clears the
	// query with one tap. Hidden while the field is empty.
	s->clear_btn = lv_btn_create(s->screen);
	lv_obj_set_size(s->clear_btn, 56, 56);
	lv_obj_align(s->clear_btn, LV_ALIGN_TOP_RIGHT, -cfg->padding - 4, top + (62 - 56) / 2);
	lv_obj_set_style_bg_opa(s->clear_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_shadow_width(s->clear_btn, 0, 0);
	lv_obj_set_style_border_width(s->clear_btn, 0, 0);
	lv_obj_set_style_pad_all(s->clear_btn, 0, 0);
	lv_obj_set_hidden(s->clear_btn, true);
	lv_obj_add_event_cb(s->clear_btn, clear_cb, LV_EVENT_CLICKED, s);

	lv_obj_t *clear_icon = lv_image_create(s->clear_btn);
	lv_image_set_src(clear_icon, &icon_clear);
	lv_obj_add_style(clear_icon, &theme_style_icon, 0);
	lv_obj_set_style_image_opa(clear_icon, LV_OPA_70, 0);
	lv_obj_center(clear_icon);

	// Room for it, so a long query does not run underneath.
	lv_obj_set_style_pad_right(s->field, 60, 0);

	ops->build_pills(s, cfg, top);
	streampage_search_paint_pills(s);

	s->keyboard = keyboard_create(s->screen, cfg->screen_width, 316, s->field, NULL, "ok", accept_cb, s);
	switcher_attach_back_gesture(s->screen);
	theme_register_refresh(ops->theme_refresh);
}

void streampage_search_open(streampage_search_t *s) {
	lv_textarea_set_text(s->field, "");
	keyboard_reset(s->keyboard);
	lv_obj_add_state(s->field, LV_STATE_FOCUSED);
	lv_obj_send_event(s->field, LV_EVENT_FOCUSED, NULL);
	refresh_clear(s);
	switch_screen(s->screen);
}
