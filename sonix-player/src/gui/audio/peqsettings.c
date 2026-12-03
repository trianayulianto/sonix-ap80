#include "peqsettings.h"

#include <stdint.h>
#include <string.h>

#include "presetsettings.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/audio/eq.h"
#include "src/system/audio/peqtarget.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"

// The page behind the PEQ gear: save the parametric chain under a name and
// load it back. The shared preset page owns the dialog, rows and menu; the
// target row below belongs to the PEQ alone.

static preset_settings_t presets;
static lv_obj_t *settings_screen;

static bool preset_for_each(bool (*cb)(const char *name, void *user), void *user) {
	return peq_preset_for_each(cb, user) >= 0;
}

static int preset_load(const char *name) {
	int ignored = 0;
	if (!peq_preset_load(name, &ignored)) {
		return -1;
	}
	return ignored;
}

static bool preset_save(const char *name) { return peq_preset_save(name); }

static bool preset_delete(const char *name) { return peq_preset_delete(name); }

static const preset_backend_t backend = {
	.for_each = preset_for_each,
	.load = preset_load,
	.save = preset_save,
	.delete_ = preset_delete,
	.empty_key = "peq_presets_empty_note",
	.save_row_in_list = false,
	.hide_back_in_dialog = false,
	.dialog_heading_indent = 56 + 14,
};

void peqsettings_set_reload_cb(void (*cb)(void)) { preset_settings_set_reload_cb(&presets, cb); }

lv_obj_t *peqsettings_screen(void) { return settings_screen; }

// Which target AutoEq downloads are fitted to: a row that names the current
// one and opens the list, grouped as PEQdB groups its curves.
#define TARGET_MAX 32
lv_obj_t *peqtarget_screen; // not static: the simulator opens it by name
static lv_obj_t *target_value;
static lv_obj_t *target_tick[TARGET_MAX];

static void refresh_target(void) {
	int t = peqtarget_get();
	if (target_value) {
		lv_label_set_text(target_value, t == PEQTARGET_HARMAN ? "Default" : peqtarget_tag(t));
	}
	for (int i = 0; i < peqtarget_count() && i < TARGET_MAX; i++) {
		if (target_tick[i]) lv_obj_set_hidden(target_tick[i], i != t);
	}
}

static void target_cb(lv_event_t *e) {
	int t = (int)(intptr_t)lv_event_get_user_data(e);
	bool changed = t != peqtarget_get();
	peqtarget_set(t);
	config_save();
	refresh_target();
	// The target only shapes the next download; say so, or the list looks dead.
	if (changed) toast_success("Applies to the next AutoEQ download: search your headphones again.");
}

static void open_target_cb(lv_event_t *e) {
	(void)e;
	refresh_target();
	switch_screen(peqtarget_screen);
}

static void build_target_page(gui_config_t *cfg) {
	peqtarget_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(peqtarget_screen, cfg, "AutoEQ target");
	const char *group = "";
	for (int i = 0; i < peqtarget_count() && i < TARGET_MAX; i++) {
		if (strcmp(group, peqtarget_group(i)) != 0) {
			group = peqtarget_group(i);
			settingsrow_heading(container, group);
		}
		lv_obj_t *row = settingsrow_action(container, peqtarget_name(i), target_cb, (void *)(intptr_t)i);
		settingsrow_name_lines(row, 2);
		target_tick[i] = lv_image_create(row);
		lv_image_set_src(target_tick[i], &icon_check_small);
		lv_obj_align(target_tick[i], LV_ALIGN_RIGHT_MID, 0, 0);
		lv_obj_remove_flag(target_tick[i], LV_OBJ_FLAG_CLICKABLE);
	}
	refresh_target();
	switcher_attach_back_gesture(peqtarget_screen);
}

void peqsettings_init(gui_config_t *cfg) {
	settings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(settings_screen, cfg, "peq_settings");

	preset_settings_init(&presets, &backend, cfg, settings_screen);

	// No factory presets here: the graphic equalizer's canned curves are ten
	// gains, which mean nothing for a parametric chain where a band also has a
	// frequency, a Q and a shape. A parametric preset is a curve someone built,
	// or the one AutoEq built for a pair of headphones.
	settingsrow_action(container, "save_preset", preset_settings_name_dialog_cb, &presets);
	settingsrow_add(container, "load_preset", NULL, preset_settings_open_list_cb, &presets);

	settingsrow_add(container, "AutoEQ target", &target_value, open_target_cb, NULL);

	preset_settings_build_list_page(&presets, "load_preset");
	build_target_page(cfg);

	switcher_attach_back_gesture(settings_screen);
}
