#ifndef PRESETSETTINGS_H
#define PRESETSETTINGS_H

#include <stdbool.h>

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/keyboard.h"

// The preset list pages of the graphic EQ, PEQ and MSEB: the save-name dialog,
// the saved-preset rows with their ellipsis menu and delete confirmation, the
// empty note, and the rebuild. Only the backend calls differ, so they live in
// preset_backend_t.
//
// One instance per page; they never share a dialog or a row list.

#define PRESET_NAME_MAX 100

typedef struct preset_backend {
	// Iterate the user's presets. Returns false to stop early.
	bool (*for_each)(bool (*cb)(const char *name, void *user), void *user);
	// -1 failed, 0 loaded, > 0 loaded with this many parts ignored.
	int (*load)(const char *name);
	bool (*save)(const char *name);
	bool (*delete_)(const char *name);

	// Page shape differences.
	const char *saved_heading_key; // heading above the user's presets, or NULL
	const char *empty_key;         // text when there are none
	bool save_row_in_list;         // the "save preset" row lives in the list itself
	bool hide_back_in_dialog;      // EQ hides the page chevron behind the dialog
	int dialog_heading_indent;

	// Called after a successful load, before the reload callback (MSEB's pills).
	void (*after_load)(void);
	// Called after a successful save (EQ rebuilds its inline list).
	void (*after_save)(void);
	// Appended after the user's presets in the same container (EQ's defaults).
	void (*append_extra)(lv_obj_t *container);
} preset_backend_t;

typedef struct preset_settings {
	const preset_backend_t *backend;
	gui_config_t *cfg;
	lv_obj_t *owner_screen;
	lv_obj_t *list_container;
	lv_obj_t *list_screen;
	lv_obj_t *empty_label;

	lv_obj_t *name_layer;
	lv_obj_t *name_field;
	keyboard_t *name_keyboard;

	void (*reload_cb)(void);

	char menu_name[PRESET_NAME_MAX + 1];
} preset_settings_t;

void preset_settings_init(preset_settings_t *ps, const preset_backend_t *backend, gui_config_t *cfg,
			  lv_obj_t *owner_screen);
void preset_settings_set_reload_cb(preset_settings_t *ps, void (*cb)(void));

// Builds a screen with a settingsrow page and the empty note; returns it.
lv_obj_t *preset_settings_build_list_page(preset_settings_t *ps, const char *title_key);
void preset_settings_set_list(preset_settings_t *ps, lv_obj_t *container, lv_obj_t *empty_label);

void preset_settings_rebuild(preset_settings_t *ps);
void preset_settings_open_list(preset_settings_t *ps);

// Event callbacks for the settings rows (user data is the preset_settings_t).
void preset_settings_open_list_cb(lv_event_t *e);
void preset_settings_name_dialog_cb(lv_event_t *e);

#endif /* PRESETSETTINGS_H */
