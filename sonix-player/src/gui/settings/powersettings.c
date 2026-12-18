#include "powersettings.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/axpcharge.h"
#include "src/system/device/led.h"
#include "src/system/device/power.h"
#include "src/system/device/system.h"

lv_obj_t *powersettings_screen;

// 80 to 100 in fives. Stopping short of full is what keeps a lithium cell
// healthy if the device mostly lives on the charger.
#define CHARGE_LIMIT_MIN 80
#define CHARGE_LIMIT_STEP 5
#define CHARGE_LIMIT_COUNT 5 // 80, 85, 90, 95, 100

static const struct {
	int minutes;
	const char *label;
} AUTO_OFF[] = {
	{15, "power_15_minutes"}, {30, "power_30_minutes"}, {60, "power_1_hour"}, {120, "power_2_hours"}, {180, "power_3_hours"}, {360, "power_6_hours"}, {720, "power_12_hours"}, {1440, "power_24_hours"}, {2880, "power_48_hours"},
};
#define AUTO_OFF_COUNT ((int)(sizeof(AUTO_OFF) / sizeof(AUTO_OFF[0])))

// The power-off timer's lengths: a fixed time from when it is switched on.
static const struct {
	int minutes;
	const char *label;
} OFF_TIMER[] = {
	{15, "power_15_minutes"}, {30, "power_30_minutes"}, {45, "power_45_minutes"}, {60, "power_1_hour"},
	{90, "power_90_minutes"}, {120, "power_2_hours"}, {180, "power_3_hours"},
};
#define OFF_TIMER_COUNT ((int)(sizeof(OFF_TIMER) / sizeof(OFF_TIMER[0])))
#define OFF_TIMER_DEFAULT 1 // 30 minutes

// How long the screen stays dark before standby. Saved in seconds under
// [power] standby_mem_seconds, which power.c reads at startup.
#define STANDBY_MIN_MINUTES 1
#define STANDBY_MAX_MINUTES 720
#define STANDBY_DEFAULT_MINUTES 1

// Preset standby waits on the slider (minutes); Custom allows any value 1-720.
static const int STANDBY_AFTER[] = {1, 2, 3, 4, 5, 10, 15, 20, 25, 30, 45, 60, 75, 90, 105, 120, 180, 240, 360, 480, 720};
#define STANDBY_AFTER_COUNT ((int)(sizeof(STANDBY_AFTER) / sizeof(STANDBY_AFTER[0])))

// The standby card while standby is off: as low as a plain toggle row.
#define STANDBY_CLOSED_H 76
#define STANDBY_OPEN_H 220

static lv_obj_t *charge_value, *charge_slider;
static lv_obj_t *auto_off_switch, *auto_off_value, *auto_off_slider, *auto_off_card;
static lv_obj_t *off_timer_switch, *off_timer_value, *off_timer_slider, *off_timer_card;
static lv_timer_t *off_timer_tick; // the time left, kept current while the page is up
static lv_obj_t *led_on_switch, *led_off_switch, *led_off_card;
static lv_obj_t *key_lock_switch;
static lv_obj_t *saver_switch;
static lv_obj_t *standby_switch, *standby_value_label, *standby_slider, *standby_custom_btn,
	*standby_stepper, *standby_card;
static lv_obj_t *standby_input_layer, *standby_input_field;
static keyboard_t *standby_input_keyboard;
static bool standby_slider_syncing;
static lv_obj_t *charge_note;
static lv_obj_t *axp_limit_switch, *axp_current_switch; // the R1's two, instead of the slider

// --- reading the saved values ---

static int charge_index(void) {
	int percent = (int)config_get_int("power", "charge_limit", 100);
	int index = (percent - CHARGE_LIMIT_MIN) / CHARGE_LIMIT_STEP;
	if (index < 0) {
		index = 0;
	}
	if (index >= CHARGE_LIMIT_COUNT) {
		index = CHARGE_LIMIT_COUNT - 1;
	}
	return index;
}

static int off_timer_index(void) {
	int minutes = (int)config_get_int("power", "off_timer_minutes", OFF_TIMER[OFF_TIMER_DEFAULT].minutes);
	for (int i = 0; i < OFF_TIMER_COUNT; i++) {
		if (OFF_TIMER[i].minutes == minutes) {
			return i;
		}
	}
	return OFF_TIMER_DEFAULT;
}

static int auto_off_index(void) {
	int minutes = (int)config_get_int("power", "auto_off_minutes", 30);
	for (int i = 0; i < AUTO_OFF_COUNT; i++) {
		if (AUTO_OFF[i].minutes == minutes) {
			return i;
		}
	}
	return 1;
}

// A wait saved by hand that is not one of the four lands on the next one up,
// or on the longest.
static int standby_minutes_clamped(int minutes) {
	if (minutes < STANDBY_MIN_MINUTES) return STANDBY_MIN_MINUTES;
	if (minutes > STANDBY_MAX_MINUTES) return STANDBY_MAX_MINUTES;
	return minutes;
}

static int standby_minutes(void) {
	int seconds = (int)config_get_int("power", "standby_mem_seconds", STANDBY_DEFAULT_MINUTES * 60);
	int minutes = (seconds + 59) / 60;
	return standby_minutes_clamped(minutes);
}

static int standby_after_index(void) {
	int minutes = standby_minutes();
	int best = 0;
	for (int i = 0; i < STANDBY_AFTER_COUNT; i++) {
		if (STANDBY_AFTER[i] == minutes) return i;
		if (STANDBY_AFTER[i] < minutes) best = i;
	}
	return best;
}

static void standby_update_value_label(void) {
	if (!standby_value_label) return;
	char buf[32];
	snprintf(buf, sizeof(buf), "%d min", standby_minutes());
	lv_label_set_text(standby_value_label, buf);
}

static void standby_set_expanded(bool expanded) {
	if (!standby_card || !standby_stepper) return;
	lv_obj_set_height(standby_card, expanded ? STANDBY_OPEN_H : STANDBY_CLOSED_H);
	lv_obj_set_hidden(standby_stepper, !expanded);
}

static void standby_set_minutes(int minutes);

static void standby_input_hide(void) {
	if (standby_input_layer) lv_obj_set_hidden(standby_input_layer, true);
	if (standby_input_field) {
		lv_obj_remove_state(standby_input_field, LV_STATE_FOCUSED);
		keyboard_show_caret(standby_input_field, false);
	}
}

static void standby_input_accept_cb(lv_event_t *e) {
	(void)e;
	if (!standby_input_field) return;
	const char *text = lv_textarea_get_text(standby_input_field);
	char *end = NULL;
	long minutes = strtol(text ? text : "", &end, 10);
	if (end == text || !end || *end != '\0' || minutes < STANDBY_MIN_MINUTES || minutes > STANDBY_MAX_MINUTES) return;
	standby_set_minutes((int)minutes);
	if (standby_slider) {
		standby_slider_syncing = true;
		lv_slider_set_value(standby_slider, standby_after_index(), LV_ANIM_OFF);
		standby_slider_syncing = false;
	}
	standby_input_hide();
}

static void standby_input_cancel_cb(lv_event_t *e) {
	(void)e;
	standby_input_hide();
}

static void standby_input_field_click_cb(lv_event_t *e) {
	(void)e;
	if (standby_input_keyboard && standby_input_field) {
		keyboard_set_field(standby_input_keyboard, standby_input_field);
		lv_obj_add_state(standby_input_field, LV_STATE_FOCUSED);
		keyboard_show_caret(standby_input_field, true);
	}
}

static void standby_input_show(void) {
	if (!standby_input_layer || !standby_input_field) return;
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", standby_minutes());
	lv_textarea_set_text(standby_input_field, buf);
	lv_obj_set_hidden(standby_input_layer, false);
	lv_obj_move_foreground(standby_input_layer);
	if (standby_input_keyboard) keyboard_set_field(standby_input_keyboard, standby_input_field);
	lv_obj_add_state(standby_input_field, LV_STATE_FOCUSED);
	keyboard_show_caret(standby_input_field, true);
}

static void standby_value_click_cb(lv_event_t *e) {
	(void)e;
	standby_input_show();
}

static void standby_set_minutes(int minutes) {
	minutes = standby_minutes_clamped(minutes);
	config_set_int("power", "standby_mem_seconds", minutes * 60);
	config_save();
	powersettings_apply();
	standby_update_value_label();
}

// --- applying them ---

static void set_checked(lv_obj_t *sw, bool on) {
	if (on) {
		lv_obj_add_state(sw, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(sw, LV_STATE_CHECKED);
	}
}

void powersettings_apply(void) {
	if (axpcharge_applies()) {
		// The R1 has no percentage slider: a percentage limit saved on it
		// becomes the 80 % switch.
		if (config_get_int("power", "charge_limit", 100) < 100) {
			config_set_int("power", "charge_limit", 100);
			config_set_bool("power", "charge_limit_80", true);
			config_save();
		}
		power_set_charge_limit(100);
		axpcharge_set(config_get_bool("power", "charge_limit_80", false), config_get_bool("power", "charge_500ma", false));
	} else {
		power_set_charge_limit(CHARGE_LIMIT_MIN + (charge_index() * CHARGE_LIMIT_STEP));
	}

	power_set_auto_off(config_get_bool("power", "auto_off", false), (uint32_t)AUTO_OFF[auto_off_index()].minutes);

	// Suspend-to-RAM standby, on by default: saves battery by suspending the
	// player shortly after the screen goes off.
	power_set_standby_enabled(config_get_bool("power", "standby_mem", true));
	power_set_standby_after((uint32_t)standby_minutes() * 60u);

	// The LED master switch comes first: with it off there is nothing for the
	// standby option to turn off, and led.c keeps the charge indicator alive
	// on its own regardless.
	led_set_enabled(config_get_bool("power", "led_on", true));
	led_set_idle_off(config_get_bool("power", "led_off_standby", true));

	input_set_key_lock(config_get_bool("power", "lock_keys_screen_off", false));

	power_set_energy_saver(config_get_bool("power", "energy_saver", false));
}

static void refresh_labels(void) {
	if (charge_value) {
		lv_label_set_text_fmt(charge_value, "%d%%", CHARGE_LIMIT_MIN + (charge_index() * CHARGE_LIMIT_STEP));
	}
	if (axp_limit_switch) {
		set_checked(axp_limit_switch, config_get_bool("power", "charge_limit_80", false));
		set_checked(axp_current_switch, config_get_bool("power", "charge_500ma", false));
	}
	lv_label_set_text(auto_off_value, tr(AUTO_OFF[auto_off_index()].label));

	// The LED master switch, and the standby option that hangs off it: with the
	// LED switched off entirely there is nothing left for the standby option to
	// do, so it greys out.
	bool led_on = config_get_bool("power", "led_on", true);
	if (led_on) {
		lv_obj_add_state(led_on_switch, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(led_on_switch, LV_STATE_CHECKED);
	}

	if (config_get_bool("power", "led_off_standby", true)) {
		lv_obj_add_state(led_off_switch, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(led_off_switch, LV_STATE_CHECKED);
	}

	if (led_on) {
		lv_obj_remove_state(led_off_switch, LV_STATE_DISABLED);
		lv_obj_set_style_opa(led_off_card, LV_OPA_COVER, 0);
	} else {
		lv_obj_add_state(led_off_switch, LV_STATE_DISABLED);
		lv_obj_set_style_opa(led_off_card, LV_OPA_40, 0);
	}

	set_checked(key_lock_switch, config_get_bool("power", "lock_keys_screen_off", false));
	set_checked(saver_switch, config_get_bool("power", "energy_saver", false));

	// Standby and its wait, on one card like the automatic power-off below.
	bool standby = config_get_bool("power", "standby_mem", true);
	if (standby) {
		lv_obj_add_state(standby_switch, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(standby_switch, LV_STATE_CHECKED);
	}
	standby_update_value_label();
	standby_set_expanded(standby);

	// One card: the slider is only on it while the toggle is on.
	bool auto_off = config_get_bool("power", "auto_off", false);
	if (auto_off) {
		lv_obj_add_state(auto_off_switch, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(auto_off_switch, LV_STATE_CHECKED);
	}
	settingsrow_toggle_slider_expanded(auto_off_card, auto_off);
}

static void charge_changed_cb(lv_event_t *e) {
	(void)e;
	int index = (int)lv_slider_get_value(charge_slider);
	config_set_int("power", "charge_limit", CHARGE_LIMIT_MIN + (index * CHARGE_LIMIT_STEP));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void axp_limit_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "charge_limit_80", lv_obj_has_state(axp_limit_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void axp_current_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "charge_500ma", lv_obj_has_state(axp_current_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void auto_off_changed_cb(lv_event_t *e) {
	(void)e;
	int index = (int)lv_slider_get_value(auto_off_slider);
	config_set_int("power", "auto_off_minutes", AUTO_OFF[index].minutes);
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void led_off_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "led_off_standby", lv_obj_has_state(led_off_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

// The master switch. With the LED off the standby option has nothing left to
// do, so it greys out -- and the charger still lights the LED regardless, so
// a charge in progress is never invisible.
static void led_on_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "led_on", lv_obj_has_state(led_on_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void key_lock_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "lock_keys_screen_off", lv_obj_has_state(key_lock_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void saver_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "energy_saver", lv_obj_has_state(saver_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void auto_off_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "auto_off", lv_obj_has_state(auto_off_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

static void standby_slider_changed_cb(lv_event_t *e) {
	(void)e;
	if (standby_slider_syncing) return;
	standby_set_minutes(STANDBY_AFTER[(int)lv_slider_get_value(standby_slider)]);
}

static void standby_toggled_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("power", "standby_mem", lv_obj_has_state(standby_switch, LV_STATE_CHECKED));
	config_save();
	powersettings_apply();
	refresh_labels();
}

// The length chosen, and while it runs, the time it will switch off at.
static void off_timer_refresh(void) {
	if (!off_timer_card) {
		return;
	}
	uint32_t left = power_off_timer_remaining_s();
	if (left) {
		lv_obj_add_state(off_timer_switch, LV_STATE_CHECKED);
		time_t at = time(NULL) + (time_t)left;
		struct tm tm;
		localtime_r(&at, &tm);
		char at_text[64];
		snprintf(at_text, sizeof(at_text), tr("power_off_timer_at"), tm.tm_hour, tm.tm_min);
		lv_label_set_text_fmt(off_timer_value, "%s · %s", tr(OFF_TIMER[off_timer_index()].label), at_text);
	} else {
		lv_obj_remove_state(off_timer_switch, LV_STATE_CHECKED);
		lv_label_set_text(off_timer_value, tr(OFF_TIMER[off_timer_index()].label));
	}
	settingsrow_toggle_slider_expanded(off_timer_card, left != 0);
}

static void off_timer_tick_cb(lv_timer_t *t) {
	(void)t;
	if (lv_screen_active() == powersettings_screen) {
		off_timer_refresh();
	}
}

static void off_timer_toggled_cb(lv_event_t *e) {
	(void)e;
	bool on = lv_obj_has_state(off_timer_switch, LV_STATE_CHECKED);
	power_off_timer_start(on ? (uint32_t)OFF_TIMER[off_timer_index()].minutes : 0);
	off_timer_refresh();
}

// A new length while it runs starts it again from now, as on a phone.
static void off_timer_changed_cb(lv_event_t *e) {
	(void)e;
	int index = (int)lv_slider_get_value(off_timer_slider);
	config_set_int("power", "off_timer_minutes", OFF_TIMER[index].minutes);
	config_save();
	if (power_off_timer_remaining_s()) {
		power_off_timer_start((uint32_t)OFF_TIMER[index].minutes);
	}
	off_timer_refresh();
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	refresh_labels();
	off_timer_refresh();
}

static void standby_input_screen_cb(lv_event_t *e) {
	(void)e;
	standby_input_hide();
}

void powersettings_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(powersettings_screen, cfg, "power");

	// Energy Saver first: it is the one switch on this page about the battery
	// lasting longer while playing (power.c).
	settingsrow_toggle(container, "power_energy_saver", &saver_switch, saver_toggled_cb);
	lv_obj_t *saver_note = lv_label_create(container);
	lv_label_set_long_mode(saver_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(saver_note, lv_pct(100));
	lv_obj_add_style(saver_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(saver_note, &font_ui_22, 0);
	lv_label_set_text(saver_note, tr("power_energy_saver_note"));

	// Suspend-to-RAM standby: suspends the player a while after the screen goes
	// off to save battery, and playback resumes on wake. On by default. The wait
	// is a numeric minute value (1-720), adjustable with the slider; Custom
	// opens a numeric input for any value in the range.
	standby_card = lv_obj_create(container);
	lv_obj_set_width(standby_card, lv_pct(100));
	lv_obj_set_height(standby_card, STANDBY_OPEN_H);
	lv_obj_add_style(standby_card, &theme_style_card, 0);
	lv_obj_set_style_radius(standby_card, 12, 0);
	lv_obj_set_style_border_width(standby_card, 0, 0);
	lv_obj_set_style_shadow_width(standby_card, 0, 0);
	lv_obj_set_style_pad_hor(standby_card, 20, 0);
	lv_obj_set_style_pad_ver(standby_card, 14, 0);
	lv_obj_set_scrollable(standby_card, false);

	// Name top left, switch top right, like every toggle row.
	lv_obj_t *standby_name = lv_label_create(standby_card);
	lv_label_set_text(standby_name, tr("power_standby_mem"));
	lv_obj_add_style(standby_name, &theme_style_text, 0);
	lv_obj_set_style_text_font(standby_name, &font_ui_24, 0);
	lv_label_set_long_mode(standby_name, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(standby_name, lv_pct(100));
	lv_obj_set_style_pad_right(standby_name, 68 + 16, 0);
	lv_obj_align(standby_name, LV_ALIGN_TOP_LEFT, 0, 0);

	standby_switch = settingsrow_switch(standby_card, standby_toggled_cb);
	lv_obj_align(standby_switch, LV_ALIGN_TOP_RIGHT, 0, -4);

	// Everything below the name/switch sits in the stepper: value label,
	// slider, Custom pill, stacked with fixed gaps so nothing collides.
	standby_stepper = lv_obj_create(standby_card);
	lv_obj_set_size(standby_stepper, lv_pct(100), 150);
	lv_obj_align(standby_stepper, LV_ALIGN_TOP_LEFT, 0, 44);
	lv_obj_set_style_bg_opa(standby_stepper, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(standby_stepper, 0, 0);
	lv_obj_set_style_pad_all(standby_stepper, 0, 0);
	// Reserve knob overhang on both sides so the slider is never cut.
	lv_obj_set_style_pad_hor(standby_stepper, 13, 0);
	lv_obj_set_scrollable(standby_stepper, false);

	standby_value_label = lv_label_create(standby_stepper);
	lv_obj_add_style(standby_value_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(standby_value_label, &font_ui_24, 0);
	lv_obj_set_style_text_align(standby_value_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_width(standby_value_label, lv_pct(100));
	lv_obj_align(standby_value_label, LV_ALIGN_TOP_MID, 0, 0);

	standby_slider = lv_slider_create(standby_stepper);
	lv_obj_set_width(standby_slider, lv_pct(100));
	lv_slider_set_range(standby_slider, 0, STANDBY_AFTER_COUNT - 1);
	lv_slider_set_mode(standby_slider, LV_SLIDER_MODE_NORMAL);
	lv_obj_set_height(standby_slider, 10);
	lv_obj_align(standby_slider, LV_ALIGN_TOP_MID, 0, 34);
	lv_obj_set_ext_click_area(standby_slider, 20);
	lv_obj_add_style(standby_slider, &theme_style_slider_track, LV_PART_MAIN);
	lv_obj_set_style_radius(standby_slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_set_style_bg_opa(standby_slider, LV_OPA_COVER, LV_PART_INDICATOR);
	lv_obj_add_style(standby_slider, &theme_style_accent_bg, LV_PART_INDICATOR);
	lv_obj_set_style_radius(standby_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
	lv_obj_set_style_bg_color(standby_slider, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_style_pad_all(standby_slider, 8, LV_PART_KNOB);
	lv_obj_set_style_shadow_width(standby_slider, 8, LV_PART_KNOB);
	theme_apply_slider_knob(standby_slider);
	lv_obj_add_event_cb(standby_slider, standby_slider_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

	standby_custom_btn = lv_btn_create(standby_stepper);
	lv_obj_set_size(standby_custom_btn, LV_SIZE_CONTENT, 64);
	lv_obj_align(standby_custom_btn, LV_ALIGN_TOP_MID, 0, 84);
	lv_obj_add_style(standby_custom_btn, &theme_style_card, 0);
	lv_obj_set_style_radius(standby_custom_btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(standby_custom_btn, 0, 0);
	lv_obj_set_style_border_width(standby_custom_btn, 0, 0);
	lv_obj_set_style_bg_color(standby_custom_btn, theme()->surface_pressed, 0);
	lv_obj_set_style_bg_opa(standby_custom_btn, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_all(standby_custom_btn, 0, 0);
	lv_obj_set_style_pad_hor(standby_custom_btn, 34, 0);
	lv_obj_set_style_pad_ver(standby_custom_btn, 0, 0);
	lv_obj_add_event_cb(standby_custom_btn, standby_value_click_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *custom_label = lv_label_create(standby_custom_btn);
	lv_label_set_text(custom_label, tr("power_custom"));
	lv_obj_add_style(custom_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(custom_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(custom_label, theme()->text_primary, 0);
	lv_label_set_long_mode(custom_label, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_set_width(custom_label, LV_SIZE_CONTENT);
	lv_obj_set_style_pad_all(custom_label, 0, 0);
	lv_obj_center(custom_label);

	standby_update_value_label();
	if (standby_slider) lv_slider_set_value(standby_slider, standby_after_index(), LV_ANIM_OFF);

	lv_obj_t *standby_note = lv_label_create(container);
	lv_label_set_long_mode(standby_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(standby_note, lv_pct(100));
	lv_obj_add_style(standby_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(standby_note, &font_ui_22, 0);
	lv_label_set_text(standby_note, tr("power_standby_mem_note"));

	lv_obj_t *standby_custom_note = lv_label_create(container);
	lv_label_set_long_mode(standby_custom_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(standby_custom_note, lv_pct(100));
	lv_obj_add_style(standby_custom_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(standby_custom_note, &font_ui_22, 0);
	lv_label_set_text(standby_custom_note, tr("power_custom_note"));

	// The R1 charges through its PMIC, which takes a lower target voltage and a
	// lower current rather than a percentage: two switches there, the slider
	// everywhere else.
	bool pmic = axpcharge_applies();
	if (pmic) {
		settingsrow_toggle(container, "power_charge_limit_80", &axp_limit_switch, axp_limit_toggled_cb);
		lv_obj_t *limit_note = lv_label_create(container);
		lv_label_set_long_mode(limit_note, LV_LABEL_LONG_WRAP);
		lv_obj_set_width(limit_note, lv_pct(100));
		lv_obj_add_style(limit_note, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(limit_note, &font_ui_22, 0);
		lv_label_set_text(limit_note, tr("power_charge_limit_80_note"));
		settingsrow_toggle(container, "power_charge_500ma", &axp_current_switch, axp_current_toggled_cb);
	} else {
		settingsrow_slider(container, "power_charge_limit", CHARGE_LIMIT_COUNT, &charge_value, &charge_slider, charge_changed_cb);
		lv_slider_set_value(charge_slider, charge_index(), LV_ANIM_OFF);
	}

	// The LED master switch, and the standby option that depends on it.
	settingsrow_toggle(container, "power_led_on", &led_on_switch, led_on_toggled_cb);
	led_off_card = settingsrow_toggle(container, "power_led_off_in_standby", &led_off_switch, led_off_toggled_cb);
	// No "turn Wi-Fi off in standby" entry: parking the radio is automatic, and
	// wifi_in_use() in power.c knows on its own when not to turn it off --
	// Qobuz, Tidal, podcasts, radio, AirPlay, DLNA, transfers.

	// The lock gesture for the buttons on the case (system.c).
	settingsrow_toggle(container, "power_lock_keys_screen_off", &key_lock_switch, key_lock_toggled_cb);
	lv_obj_t *key_lock_note = lv_label_create(container);
	lv_label_set_long_mode(key_lock_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(key_lock_note, lv_pct(100));
	lv_obj_add_style(key_lock_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(key_lock_note, &font_ui_22, 0);
	lv_label_set_text(key_lock_note, tr("power_lock_keys_screen_off_note"));

	// Toggle and "after how long" on one card: the slider is only there while
	// the option is on.
	auto_off_card = settingsrow_toggle_slider(container, "power_auto_power_off", AUTO_OFF_COUNT, &auto_off_switch, &auto_off_value, &auto_off_slider, auto_off_toggled_cb, auto_off_changed_cb);
	lv_slider_set_value(auto_off_slider, auto_off_index(), LV_ANIM_OFF);

	// If the charger driver has no control node there is nothing to enforce
	// the limit with, and saying so is better than a setting that silently
	// does nothing.
	charge_note = lv_label_create(container);
	lv_label_set_long_mode(charge_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(charge_note, lv_pct(100));
	lv_obj_add_style(charge_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(charge_note, &font_ui_22, 0);
	lv_label_set_text(charge_note, pmic || power_charge_limit_supported() ? tr("power_auto_off_note") : tr("power_charge_limit_unavailable"));

	// The power-off timer: switched on, the player goes off after the chosen
	// time whatever it is doing, then the switch is off again.
	off_timer_card = settingsrow_toggle_slider(container, "power_off_timer", OFF_TIMER_COUNT, &off_timer_switch, &off_timer_value, &off_timer_slider, off_timer_toggled_cb, off_timer_changed_cb);
	lv_slider_set_value(off_timer_slider, off_timer_index(), LV_ANIM_OFF);
	lv_obj_t *off_timer_note = lv_label_create(container);
	lv_label_set_long_mode(off_timer_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(off_timer_note, lv_pct(100));
	lv_obj_add_style(off_timer_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(off_timer_note, &font_ui_22, 0);
	lv_label_set_text(off_timer_note, tr("power_off_timer_note"));
	off_timer_refresh();
	off_timer_tick = lv_timer_create(off_timer_tick_cb, 20000, NULL);

	// The control centre has the same Energy Saver switch: the page shows
	// whatever it was last set to, wherever.
	lv_obj_add_event_cb(powersettings_screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

	lv_obj_add_event_cb(powersettings_screen, standby_input_screen_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(powersettings_screen, standby_input_screen_cb, LV_EVENT_SCREEN_UNLOADED, NULL);

	// Custom standby input overlay: tap Custom to type minutes directly.
	standby_input_layer = lv_obj_create(powersettings_screen);
	lv_obj_set_size(standby_input_layer, cfg->screen_width, cfg->screen_height);
	lv_obj_align(standby_input_layer, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_obj_add_style(standby_input_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(standby_input_layer, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(standby_input_layer, 0, 0);
	lv_obj_set_style_radius(standby_input_layer, 0, 0);
	lv_obj_set_style_pad_all(standby_input_layer, 0, 0);
	lv_obj_set_scrollable(standby_input_layer, false);
	lv_obj_set_hidden(standby_input_layer, true);

	lv_obj_t *standby_input_title = lv_label_create(standby_input_layer);
	lv_label_set_text(standby_input_title, tr("power_standby_mem"));
	lv_label_set_long_mode(standby_input_title, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(standby_input_title, &theme_style_text, 0);
	lv_obj_set_style_text_font(standby_input_title, &font_ui_24, 0);
	lv_obj_align(standby_input_title, LV_ALIGN_TOP_LEFT, cfg->padding + 56 + 14, cfg->padding + cfg->top_bar_height + 10);

	lv_obj_t *standby_input_hint = lv_label_create(standby_input_layer);
	lv_label_set_text(standby_input_hint, "1-720 min");
	lv_label_set_long_mode(standby_input_hint, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(standby_input_hint, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(standby_input_hint, &font_ui_22, 0);
	lv_obj_align(standby_input_hint, LV_ALIGN_TOP_LEFT, cfg->padding + 56 + 14, cfg->padding + cfg->top_bar_height + 42);

	lv_obj_t *standby_input_cancel = lv_btn_create(standby_input_layer);
	lv_obj_set_size(standby_input_cancel, 56, 56);
	lv_obj_align(standby_input_cancel, LV_ALIGN_TOP_RIGHT, -cfg->padding, cfg->padding + cfg->top_bar_height);
	lv_obj_set_style_bg_opa(standby_input_cancel, LV_OPA_TRANSP, 0);
	lv_obj_set_style_pad_all(standby_input_cancel, 0, 0);
	lv_obj_set_style_border_width(standby_input_cancel, 0, 0);
	lv_obj_set_style_shadow_width(standby_input_cancel, 0, 0);
	lv_obj_add_event_cb(standby_input_cancel, standby_input_cancel_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *standby_input_cancel_icon = lv_image_create(standby_input_cancel);
	lv_image_set_src(standby_input_cancel_icon, &icon_close);
	lv_obj_add_style(standby_input_cancel_icon, &theme_style_icon, 0);
	lv_obj_center(standby_input_cancel_icon);

	standby_input_field = lv_textarea_create(standby_input_layer);
	lv_textarea_set_one_line(standby_input_field, true);
	lv_textarea_set_max_length(standby_input_field, 3);
	lv_textarea_set_accepted_chars(standby_input_field, "0123456789");
	lv_textarea_set_placeholder_text(standby_input_field, "1-720");
	lv_obj_set_size(standby_input_field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(standby_input_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(standby_input_field, LV_ALIGN_TOP_LEFT, cfg->padding, cfg->padding + cfg->top_bar_height + 92);
	lv_obj_add_style(standby_input_field, &theme_style_card, 0);
	lv_obj_set_style_radius(standby_input_field, 12, 0);
	lv_obj_set_style_border_width(standby_input_field, 0, 0);
	lv_obj_set_style_shadow_width(standby_input_field, 0, 0);
	lv_obj_set_style_pad_all(standby_input_field, 14, 0);
	lv_obj_set_style_text_font(standby_input_field, &font_ui_24, 0);
	keyboard_style_caret(standby_input_field);
	lv_obj_add_event_cb(standby_input_field, standby_input_field_click_cb, LV_EVENT_CLICKED, NULL);

	standby_input_keyboard = keyboard_create(standby_input_layer, cfg->screen_width, 316, standby_input_field, NULL,
										 "ok", standby_input_accept_cb, NULL);

	// Everything saved becomes effective now, at startup -- including the LED
	// standby option, which lives in led.c rather than power.c.
	powersettings_apply();
	refresh_labels();
}
