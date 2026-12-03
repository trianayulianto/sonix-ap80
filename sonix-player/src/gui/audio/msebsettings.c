#include "msebsettings.h"

#include <stdint.h>

#include "presetsettings.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/eq.h"
#include "src/system/core/lang.h"

// The MSEB settings page: the shared preset list plus the slider travel pills,
// which are the only part the other equalizers do not have.

static preset_settings_t presets;
static lv_obj_t *settings_screen;
static lv_obj_t *range_buttons[3];
static const int RANGE_VALUES[3] = {20, 40, 100};

static bool preset_for_each(bool (*cb)(const char *name, void *user), void *user) {
	return mseb_preset_for_each(cb, user) >= 0;
}

static int preset_load(const char *name) { return mseb_preset_load(name) ? 0 : -1; }

static bool preset_save(const char *name) { return mseb_preset_save(name); }

static bool preset_delete(const char *name) { return mseb_preset_delete(name); }

static void refresh_range_buttons(void) {
	int active = mseb_get_range();
	for (int i = 0; i < 3; i++) {
		if (!range_buttons[i]) {
			continue;
		}
		bool on = RANGE_VALUES[i] == active;
		lv_obj_set_style_bg_color(range_buttons[i], on ? theme()->accent : theme()->surface_pressed, 0);
		lv_obj_set_style_text_color(lv_obj_get_child(range_buttons[i], 0),
									on ? lv_color_white() : theme()->text_primary, 0);
	}
}

static void range_pick_cb(lv_event_t *e) {
	int range = (int)(intptr_t)lv_event_get_user_data(e);
	mseb_set_range(range);
	refresh_range_buttons();
	if (presets.reload_cb) {
		presets.reload_cb(); // the sliders' ends just moved
	}
}

static lv_obj_t *make_range_pill(lv_obj_t *parent, const char *text, int range) {
	lv_obj_t *btn = lv_btn_create(parent);
	lv_obj_set_size(btn, LV_SIZE_CONTENT, 64);
	// Tight, because "-100 +100" is a wide label and all three have to fit
	// the card without the last one running off its right edge.
	lv_obj_set_style_pad_hor(btn, 10, 0);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0); // the Adwaita pill, like the clock position
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_add_event_cb(btn, range_pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)range);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, text);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
	lv_obj_center(label);

	return btn;
}

static const preset_backend_t backend = {
	.for_each = preset_for_each,
	.load = preset_load,
	.save = preset_save,
	.delete_ = preset_delete,
	.empty_key = "no_saved_presets",
	.save_row_in_list = false,
	.hide_back_in_dialog = false,
	.dialog_heading_indent = 56 + 14,
	.after_load = refresh_range_buttons,
};

void msebsettings_set_reload_cb(void (*cb)(void)) { preset_settings_set_reload_cb(&presets, cb); }

lv_obj_t *msebsettings_screen(void) { return settings_screen; }

void msebsettings_init(gui_config_t *cfg) {
	settings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(settings_screen, cfg, "mseb_settings");

	preset_settings_init(&presets, &backend, cfg, settings_screen);

	settingsrow_action(container, "save_preset", preset_settings_name_dialog_cb, &presets);
	settingsrow_add(container, "load_preset", NULL, preset_settings_open_list_cb, &presets);

	// The slider travel, as pills: the same shape the clock position uses.
	lv_obj_t *card = lv_obj_create(container);
	lv_obj_set_width(card, lv_pct(100));
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_add_style(card, &theme_style_card, 0);
	lv_obj_set_style_radius(card, 12, 0);
	lv_obj_set_style_border_width(card, 0, 0);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 16, 0);
	lv_obj_set_style_pad_row(card, 12, 0);
	lv_obj_set_scrollable(card, false);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	lv_obj_t *title = lv_label_create(card);
	lv_label_set_text(title, tr("mseb_change_range"));
	lv_obj_add_style(title, &theme_style_text, 0);
	lv_obj_set_style_text_font(title, &font_ui_24, 0);

	lv_obj_t *pills = lv_obj_create(card);
	lv_obj_set_width(pills, lv_pct(100));
	lv_obj_set_height(pills, LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(pills, 0, 0);
	lv_obj_set_style_border_width(pills, 0, 0);
	lv_obj_set_style_pad_all(pills, 0, 0);
	lv_obj_set_style_pad_column(pills, 8, 0);
	lv_obj_set_scrollable(pills, false);
	lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	range_buttons[0] = make_range_pill(pills, "-20 +20", 20);
	range_buttons[1] = make_range_pill(pills, "-40 +40", 40);
	range_buttons[2] = make_range_pill(pills, "-100 +100", 100);
	refresh_range_buttons();

	preset_settings_build_list_page(&presets, "load_preset");

	switcher_attach_back_gesture(settings_screen);
	theme_register_refresh(refresh_range_buttons);
}
