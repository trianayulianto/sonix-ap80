#include "eqsettings.h"

#include <stdint.h>

#include "presetsettings.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/toast.h"
#include "src/system/audio/eq.h"
#include "src/system/core/lang.h"

// The page: saving the current curve, the user's own presets, and the
// ready-made ones. The dialog, rows, menu and delete confirmation are the
// shared preset page; the graphic equalizer adds its factory curves and the
// inline list.

static preset_settings_t presets;
static lv_obj_t *settings_screen;

static bool preset_for_each(bool (*cb)(const char *name, void *user), void *user) {
	return eq_preset_for_each(cb, user) >= 0;
}

static int preset_load(const char *name) { return eq_preset_load(name) ? 0 : -1; }

static bool preset_save(const char *name) { return eq_preset_save(name); }

static bool preset_delete(const char *name) { return eq_preset_delete(name); }

static void applied(const char *toast) {
	if (presets.reload_cb) {
		presets.reload_cb();
	}
	toast_success(toast);
	back_btn_cb(NULL);
}

static void default_preset_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index < 0 || index >= EQ_DEFAULT_PRESET_COUNT) {
		return;
	}
	eq_apply_preset(&EQ_DEFAULT_PRESETS[index]);
	applied("eq_preset_applied");
}

static void append_defaults(lv_obj_t *container) {
	settingsrow_heading(container, "eq_default_presets");
	for (int i = 0; i < EQ_DEFAULT_PRESET_COUNT; i++) {
		settingsrow_action(container, EQ_DEFAULT_PRESETS[i].name, default_preset_cb, (void *)(intptr_t)i);
	}
}

static void after_save(void) {
	preset_settings_rebuild(&presets);
	if (presets.reload_cb) {
		presets.reload_cb();
	}
}

static const preset_backend_t backend = {
	.for_each = preset_for_each,
	.load = preset_load,
	.save = preset_save,
	.delete_ = preset_delete,
	.saved_heading_key = "eq_saved_presets",
	.empty_key = "no_saved_presets",
	.save_row_in_list = true,
	.hide_back_in_dialog = true,
	.dialog_heading_indent = 0,
	.after_save = after_save,
	.append_extra = append_defaults,
};

void eqsettings_set_reload_cb(void (*cb)(void)) { preset_settings_set_reload_cb(&presets, cb); }

void eqsettings_open(void) {
	preset_settings_rebuild(&presets);
	switch_screen(settings_screen);
}

void eqsettings_init(gui_config_t *cfg) {
	settings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(settings_screen, cfg, "eq_presets");

	preset_settings_init(&presets, &backend, cfg, settings_screen);
	preset_settings_set_list(&presets, container, NULL);

	switcher_attach_back_gesture(settings_screen);
}
