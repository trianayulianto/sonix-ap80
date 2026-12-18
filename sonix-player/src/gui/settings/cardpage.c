#include "cardpage.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/device/sysinfo.h"
#include "src/system/device/system.h"
#include "src/system/device/usb.h"

lv_obj_t *cardpage_screen;

#define DASH "\xE2\x80\x94" // an em dash, where there is nothing to say

// Freeing clusters writes the card's allocation table: not with a battery
// that could give out half way, unless a charger is in.
#define REPAIR_MIN_BATTERY 20

static lv_obj_t *used_value, *free_value, *fs_value, *state_value;
static lv_obj_t *check_row, *check_note;

// A check is running on its own thread; the row waits for it.
static bool working;
// What the check last found, kept so a refresh of the page does not wipe it:
// written out, or a language key. Empty before the first check.
static char check_text[256];
static bool check_text_is_key;

// The kernel's name for a filesystem as people know it.
static const char *fs_name(const char *type) {
	if (strcmp(type, "vfat") == 0 || strcmp(type, "msdos") == 0) {
		return "FAT32";
	}
	if (strcmp(type, "exfat") == 0) {
		return "exFAT";
	}
	if (strcmp(type, "fuseblk") == 0 || strncmp(type, "ntfs", 4) == 0) {
		return "NTFS";
	}
	return type;
}

static void refresh(void) {
	if (!state_value) {
		return;
	}

	bool with_computer = usb_storage_active();
	sysinfo_storage_t usage;
	bool present = !with_computer && storage_sd_ready() && sysinfo_sd_usage(&usage) && usage.present;

	if (!present) {
		lv_label_set_text(used_value, DASH);
		lv_label_set_text(free_value, DASH);
		lv_label_set_text(fs_value, DASH);
		lv_label_set_text(state_value, tr(with_computer ? "cardpage_state_computer" : "system_no_card"));
	} else {
		char used[32], total[32], text[96];
		sysinfo_format_size(usage.used, used, sizeof(used));
		sysinfo_format_size(usage.total, total, sizeof(total));
		snprintf(text, sizeof(text), "%s / %s", used, total);
		lv_label_set_text(used_value, text);
		sysinfo_format_size(usage.free, text, sizeof(text));
		lv_label_set_text(free_value, text);

		char type[64];
		lv_label_set_text(fs_value, storage_card_fstype(type, sizeof(type)) ? fs_name(type) : DASH);

		const char *state = working					   ? "cardpage_state_checking"
							: !storage_sd_writable()	   ? "cardpage_state_readonly"
							: storage_check_found_unclean() ? "cardpage_state_unclean"
														   : "cardpage_state_ok";
		lv_label_set_text(state_value, tr(state));
	}

	bool can_check = present && storage_check_supported();
	lv_obj_set_hidden(check_row, !can_check);
	lv_obj_set_hidden(check_note, !can_check);

	if (working) {
		return; // the row that is working says so itself
	}
	lv_label_set_text(check_note, !check_text[0]	  ? tr("cardpage_check_note")
								  : check_text_is_key ? tr(check_text)
													  : check_text);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	refresh();
}

// ---------------------------------------------------------------------------
// checking
//
// Two steps. The first only reads the card and says what it found. When that
// is lost clusters and nothing else, it asks before the second, which frees
// them. The second does not take the first's word for anything: it reads the
// whole card again before it writes (storage_check_card).
// ---------------------------------------------------------------------------

typedef struct {
	bool repair;
	storage_check_result_t result;
	uint64_t lost_bytes;
} check_job_t;

static void check_start(bool repair);

static bool battery_ok_for_repair(void) {
	if (read_battery_charging()) {
		return true;
	}
	char *percent = read_battery_percent();
	int level = percent ? atoi(percent) : 100;
	free(percent);
	return level >= REPAIR_MIN_BATTERY;
}

static void repair_confirmed(void *user) {
	(void)user;
	if (!battery_ok_for_repair()) {
		confirm_notice("cardpage_check", "cardpage_battery_low");
		return;
	}
	check_start(true);
}

static void check_done_cb(void *user) {
	check_job_t *job = user;
	working = false;
	check_text_is_key = true;
	char size[32];
	sysinfo_format_size(job->lost_bytes, size, sizeof(size));
	bool ask = false;

	switch (job->result) {
	case STORAGE_CHECK_CLEAN:
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_clean");
		break;
	case STORAGE_CHECK_LOST:
		snprintf(check_text, sizeof(check_text), tr("cardpage_check_lost"), size);
		check_text_is_key = false;
		ask = true;
		break;
	case STORAGE_CHECK_REPAIRED:
		snprintf(check_text, sizeof(check_text), tr("cardpage_check_repaired"), size);
		check_text_is_key = false;
		break;
	case STORAGE_CHECK_DAMAGED:
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_damaged");
		break;
	case STORAGE_CHECK_NO_CARD:
		snprintf(check_text, sizeof(check_text), "%s", "system_no_card");
		break;
	case STORAGE_CHECK_BUSY:
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_busy");
		break;
	case STORAGE_CHECK_READ_ONLY:
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_read_only");
		break;
	case STORAGE_CHECK_UNSUPPORTED:
	case STORAGE_CHECK_FAILED:
	default:
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_failed");
		break;
	}
	free(job);
	refresh();

	if (ask) {
		confirm_show("cardpage_check", "cardpage_check_lost_confirm", "cardpage_check_repair", repair_confirmed, NULL);
	}
}

static void *check_thread(void *arg) {
	check_job_t *job = arg;
	job->result = storage_check_card(job->repair, &job->lost_bytes);
	if (!gui_post(check_done_cb, job)) {
		free(job); // the interface is gone; so is the page
	}
	return NULL;
}

static void check_start(bool repair) {
	if (working) {
		return;
	}
	check_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->repair = repair;
	working = true;
	lv_label_set_text(check_note, tr(repair ? "cardpage_repairing" : "cardpage_checking"));
	refresh();

	pthread_t thread;
	if (pthread_create(&thread, NULL, check_thread, job) != 0) {
		free(job);
		working = false;
		snprintf(check_text, sizeof(check_text), "%s", "cardpage_check_failed");
		check_text_is_key = true;
		refresh();
		return;
	}
	pthread_detach(thread);
}

static void check_confirmed(void *user) {
	(void)user;
	check_start(false);
}

static void check_clicked_cb(lv_event_t *e) {
	(void)e;
	if (working) {
		return;
	}
	if (usb_storage_active() || !storage_sd_ready()) {
		confirm_notice("cardpage_check", usb_storage_active() ? "cardpage_state_computer" : "system_no_card");
		return;
	}
	// The check stops the music and closes the library for as long as it
	// reads the card: said before it starts.
	confirm_show("cardpage_check", "cardpage_check_confirm", "cardpage_check_go", check_confirmed, NULL);
}

// ---------------------------------------------------------------------------
// building the page
// ---------------------------------------------------------------------------

static lv_obj_t *info_row(lv_obj_t *parent, const char *name, lv_obj_t **value_out) {
	lv_obj_t *row = settingsrow_add(parent, name, value_out, NULL, NULL);
	lv_obj_set_clickable(row, false);
	return row;
}

static lv_obj_t *note(lv_obj_t *parent, const char *key) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_20, 0);
	lv_label_set_text(label, tr(key));
	return label;
}

void cardpage_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(cardpage_screen, cfg, "cardpage_title");

	info_row(container, "cardpage_used", &used_value);
	info_row(container, "cardpage_free", &free_value);
	info_row(container, "cardpage_filesystem", &fs_value);
	info_row(container, "cardpage_state", &state_value);

	check_row = settingsrow_action(container, "cardpage_check", check_clicked_cb, NULL);
	check_note = note(container, "cardpage_check_note");

	refresh();
	lv_obj_add_event_cb(cardpage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(cardpage_screen);
	theme_register_refresh(refresh);
}
