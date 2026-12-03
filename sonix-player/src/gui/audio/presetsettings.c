#include "presetsettings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

typedef struct {
	preset_settings_t *ps;
	char *name;
} row_data_t;

typedef struct {
	preset_settings_t *ps;
	int count;
} row_ctx_t;

static void rebuild_rows(preset_settings_t *ps);

static void name_layer_hide(preset_settings_t *ps) {
	if (ps->name_layer) {
		lv_obj_set_hidden(ps->name_layer, true);
	}
	if (ps->backend->hide_back_in_dialog) {
		back_btn_hide_on_screen(ps->owner_screen, false);
	}
}

static void name_cancel_cb(lv_event_t *e) {
	preset_settings_t *ps = lv_event_get_user_data(e);
	name_layer_hide(ps);
}

static void name_accept_cb(lv_event_t *e) {
	preset_settings_t *ps = lv_event_get_user_data(e);

	const char *typed = lv_textarea_get_text(ps->name_field);
	char name[PRESET_NAME_MAX + 1];
	snprintf(name, sizeof(name), "%s", typed ? typed : "");

	size_t len = strlen(name);
	while (len > 0 && name[len - 1] == ' ') {
		name[--len] = '\0';
	}
	if (len == 0) {
		gui_notify_popup("name_required");
		return;
	}

	if (!ps->backend->save(name)) {
		gui_notify_popup("cannot_save_the_preset");
		return;
	}

	name_layer_hide(ps);
	if (ps->backend->after_save) {
		ps->backend->after_save();
	}
	toast_success("preset_saved");
}

static void open_name_dialog(preset_settings_t *ps) {
	lv_textarea_set_text(ps->name_field, "");
	keyboard_reset(ps->name_keyboard);
	// Nothing ever taps this field (the keys type straight into it), so focus is
	// forced on it; otherwise the caret sits there without blinking.
	lv_obj_add_state(ps->name_field, LV_STATE_FOCUSED);
	lv_obj_send_event(ps->name_field, LV_EVENT_FOCUSED, NULL);
	lv_obj_set_hidden(ps->name_layer, false);
	lv_obj_move_foreground(ps->name_layer);
	// EQ's layer has its own close in the corner: the chevron would leave the
	// page with the keyboard still up, so it goes while the layer is up.
	if (ps->backend->hide_back_in_dialog) {
		back_btn_hide_on_screen(ps->owner_screen, true);
	}
}

void preset_settings_name_dialog_cb(lv_event_t *e) {
	preset_settings_t *ps = lv_event_get_user_data(e);
	if (ps) {
		open_name_dialog(ps);
	}
}

static void row_delete_cb(lv_event_t *e) {
	row_data_t *row = lv_event_get_user_data(e);
	if (!row) {
		return;
	}
	free(row->name);
	free(row);
}

static void preset_clicked_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	row_data_t *row = lv_event_get_user_data(e);
	if (!row || !row->name) {
		return;
	}

	int result = row->ps->backend->load(row->name);
	if (result < 0) {
		gui_notify_popup("cannot_load_the_preset");
		return;
	}

	if (row->ps->backend->after_load) {
		row->ps->backend->after_load();
	}
	if (row->ps->reload_cb) {
		row->ps->reload_cb();
	}
	if (result > 0) {
		// Said plainly rather than left for the ear to find: the curve that
		// plays is not the whole of the one in the file.
		char message[256];
		snprintf(message, sizeof(message), tr("peq_preset_loaded_partly"), result);
		gui_notify_popup(message);
	} else {
		toast_success("preset_loaded");
	}
	back_btn_cb(NULL);
}

static void do_delete_preset(void *user) {
	preset_settings_t *ps = user;
	if (ps->menu_name[0] && ps->backend->delete_(ps->menu_name)) {
		rebuild_rows(ps);
	}
	ps->menu_name[0] = '\0';
}

static void menu_delete_action(void *user) {
	preset_settings_t *ps = user;
	if (!ps->menu_name[0]) {
		return;
	}
	char message[PRESET_NAME_MAX + 64];
	snprintf(message, sizeof(message), tr("remove_from_card_confirm_note"), ps->menu_name);
	confirm_show("delete_the_preset", message, "delete", do_delete_preset, ps);
}

static void preset_menu_cb(lv_event_t *e) {
	lv_event_stop_bubbling(e);
	row_data_t *row = lv_event_get_user_data(e);
	if (!row || !row->name) {
		return;
	}
	snprintf(row->ps->menu_name, sizeof(row->ps->menu_name), "%s", row->name);

	popover_item_t items[1] = {
		{"delete", menu_delete_action, row->ps},
	};
	popover_show(lv_event_get_current_target(e), items, 1);
}

static bool add_preset_row(const char *name, void *user) {
	row_ctx_t *ctx = user;
	preset_settings_t *ps = ctx->ps;
	ctx->count++;
	row_data_t *data = malloc(sizeof(*data));
	if (!data) {
		return true;
	}
	data->ps = ps;
	data->name = strdup(name);
	if (!data->name) {
		free(data);
		return true;
	}

	lv_obj_t *row = lv_btn_create(ps->list_container);
	lv_obj_set_size(row, lv_pct(100), 84);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(row, 12, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 16, 0);
	lv_obj_set_style_pad_column(row, 14, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_add_event_cb(row, preset_clicked_cb, LV_EVENT_CLICKED, data);
	lv_obj_add_event_cb(row, row_delete_cb, LV_EVENT_DELETE, data);

	lv_obj_t *icon = lv_image_create(row);
	lv_image_set_src(icon, &icon_equalizer);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);

	lv_obj_t *label = lv_label_create(row);
	lv_label_set_text(label, name);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_flex_grow(label, 1);
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	// Two lines at most, the second ending in an ellipsis.
	lv_obj_set_style_max_height(label,
								2 * lv_font_get_line_height(&font_ui_24) +
									lv_obj_get_style_text_line_space(label, LV_PART_MAIN),
								0);

	lv_obj_t *menu_btn = lv_btn_create(row);
	lv_obj_set_size(menu_btn, 44, 44);
	lv_obj_set_style_bg_opa(menu_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(menu_btn, 0, 0);
	lv_obj_set_style_shadow_width(menu_btn, 0, 0);
	lv_obj_set_style_pad_all(menu_btn, 0, 0);
	lv_obj_add_event_cb(menu_btn, preset_menu_cb, LV_EVENT_CLICKED, data);

	lv_obj_t *dots = lv_image_create(menu_btn);
	lv_image_set_src(dots, &icon_ellipsis_vertical);
	lv_obj_add_style(dots, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(dots, LV_OPA_COVER, 0);
	lv_obj_center(dots);

	return true;
}

static void rebuild_rows(preset_settings_t *ps) {
	lv_obj_clean(ps->list_container);

	if (ps->backend->save_row_in_list) {
		settingsrow_action(ps->list_container, "save_preset", preset_settings_name_dialog_cb, ps);
	}

	if (ps->backend->saved_heading_key) {
		settingsrow_heading(ps->list_container, ps->backend->saved_heading_key);
	}

	row_ctx_t ctx = {.ps = ps, .count = 0};
	ps->backend->for_each(add_preset_row, &ctx);
	int count = ctx.count;

	if (count == 0) {
		if (ps->empty_label) {
			lv_obj_set_hidden(ps->empty_label, false);
		} else {
			lv_obj_t *empty = lv_label_create(ps->list_container);
			lv_label_set_text(empty, tr(ps->backend->empty_key));
			lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
			lv_obj_set_width(empty, lv_pct(100));
			lv_obj_add_style(empty, &theme_style_text_dim, 0);
			lv_obj_set_style_text_font(empty, &font_ui_22, 0);
		}
	} else if (ps->empty_label) {
		lv_obj_set_hidden(ps->empty_label, true);
	}

	if (ps->backend->append_extra) {
		ps->backend->append_extra(ps->list_container);
	}
}

void preset_settings_rebuild(preset_settings_t *ps) { rebuild_rows(ps); }

void preset_settings_open_list(preset_settings_t *ps) {
	rebuild_rows(ps);
	switch_screen(ps->list_screen);
}

void preset_settings_open_list_cb(lv_event_t *e) {
	preset_settings_t *ps = lv_event_get_user_data(e);
	if (ps) {
		preset_settings_open_list(ps);
	}
}

void preset_settings_set_list(preset_settings_t *ps, lv_obj_t *container, lv_obj_t *empty_label) {
	ps->list_container = container;
	ps->empty_label = empty_label;
}

lv_obj_t *preset_settings_build_list_page(preset_settings_t *ps, const char *title_key) {
	lv_obj_t *screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(screen, ps->cfg, title_key);

	lv_obj_t *empty = lv_label_create(screen);
	lv_label_set_text(empty, tr(ps->backend->empty_key));
	lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(empty, ps->cfg->screen_width - 4 * ps->cfg->padding);
	lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(empty, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(empty, &font_ui_24, 0);
	lv_obj_align(empty, LV_ALIGN_TOP_MID, 0, settingsrow_content_top(ps->cfg) + 100);
	lv_obj_set_hidden(empty, true);

	ps->list_screen = screen;
	preset_settings_set_list(ps, container, empty);
	switcher_attach_back_gesture(screen);
	return screen;
}

static void build_name_dialog(preset_settings_t *ps) {
	gui_config_t *cfg = ps->cfg;

	ps->name_layer = lv_obj_create(ps->owner_screen);
	lv_obj_set_size(ps->name_layer, cfg->screen_width, cfg->screen_height);
	lv_obj_align(ps->name_layer, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_obj_add_style(ps->name_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(ps->name_layer, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(ps->name_layer, 0, 0);
	lv_obj_set_style_radius(ps->name_layer, 0, 0);
	lv_obj_set_style_pad_all(ps->name_layer, 0, 0);
	lv_obj_set_scrollable(ps->name_layer, false);
	lv_obj_set_hidden(ps->name_layer, true);

	lv_obj_t *heading = lv_label_create(ps->name_layer);
	lv_label_set_text(heading, tr("preset_name"));
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_style_text_font(heading, &font_ui_24, 0);
	lv_obj_align(heading, LV_ALIGN_TOP_LEFT, cfg->padding + ps->backend->dialog_heading_indent,
				 cfg->padding + cfg->top_bar_height + 10);

	lv_obj_t *cancel = lv_btn_create(ps->name_layer);
	lv_obj_set_size(cancel, 56, 56);
	lv_obj_align(cancel, LV_ALIGN_TOP_RIGHT, -cfg->padding, cfg->padding + cfg->top_bar_height);
	lv_obj_set_style_bg_opa(cancel, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(cancel, 0, 0);
	lv_obj_set_style_shadow_width(cancel, 0, 0);
	lv_obj_set_style_pad_all(cancel, 0, 0);
	lv_obj_add_event_cb(cancel, name_cancel_cb, LV_EVENT_CLICKED, ps);

	lv_obj_t *cancel_icon = lv_image_create(cancel);
	lv_image_set_src(cancel_icon, &icon_close);
	lv_obj_add_style(cancel_icon, &theme_style_icon, 0);
	lv_obj_center(cancel_icon);

	ps->name_field = lv_textarea_create(ps->name_layer);
	lv_textarea_set_one_line(ps->name_field, true);
	lv_textarea_set_max_length(ps->name_field, PRESET_NAME_MAX);
	lv_textarea_set_placeholder_text(ps->name_field, tr("name"));
	lv_obj_set_size(ps->name_field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(ps->name_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(ps->name_field, LV_ALIGN_TOP_LEFT, cfg->padding, cfg->padding + cfg->top_bar_height + 60);
	lv_obj_add_style(ps->name_field, &theme_style_card, 0);
	lv_obj_set_style_radius(ps->name_field, 12, 0);
	lv_obj_set_style_border_width(ps->name_field, 0, 0);
	lv_obj_set_style_shadow_width(ps->name_field, 0, 0);
	lv_obj_set_style_pad_all(ps->name_field, 14, 0);
	lv_obj_set_style_text_font(ps->name_field, &font_ui_24, 0);
	keyboard_style_caret(ps->name_field);

	ps->name_keyboard = keyboard_create(ps->name_layer, cfg->screen_width, 316, ps->name_field, NULL, "ok",
										name_accept_cb, ps);
}

void preset_settings_init(preset_settings_t *ps, const preset_backend_t *backend, gui_config_t *cfg,
			  lv_obj_t *owner_screen) {
	ps->backend = backend;
	ps->cfg = cfg;
	ps->owner_screen = owner_screen;
	build_name_dialog(ps);
}

void preset_settings_set_reload_cb(preset_settings_t *ps, void (*cb)(void)) { ps->reload_cb = cb; }
