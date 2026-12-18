#include "systempage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "src/gui/shell/confirm.h"
#include "src/gui/shell/easteregg.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/settings/fwupdate.h"
#include "src/gui/settings/settings.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/config.h"
#include "src/system/device/factoryreset.h"
#include "src/system/audio/headset.h"
#include "src/system/core/lang.h"
#include "src/system/device/bootdirect.h"
#include "src/system/device/power.h"
#include "src/system/device/sonixpkg.h"
#include "src/system/device/sysinfo.h"
#include "src/gui/settings/cardpage.h"
#include "src/system/device/usb.h"
#include "src/system/device/system.h"

lv_obj_t *systempage_screen;
lv_obj_t *sysinfo_screen;

// The headset controls are under Settings > More (see settings.c). System is
// entered to update the firmware or wipe the device, twice a year, which has
// nothing to do with a switch touched when headphones change.

// ---------------------------------------------------------------------------
// Firmware update
//
//   battery below 30% and not charging -> refuse, and say why
//   otherwise                          -> the update card (fwupdate.h): from
//                                         the internet or from the card
// ---------------------------------------------------------------------------

#define FIRMWARE_MIN_BATTERY_PERCENT 30

static void firmware_clicked_cb(lv_event_t *e) {
	(void)e;

	// Charge check first, like the stock player: an update that loses power
	// halfway leaves the device in recovery with a half-written kernel, the one
	// failure here that cannot be undone from the UI. An unreadable level must
	// not block the update: the reader returns "!!" when it cannot find the
	// gauge (the host build, and any firmware naming that sysfs node
	// differently), and refusing to update over a battery nobody can measure
	// would be the opposite of useful.
	char *percent_text = read_battery_percent();
	int percent = 100;
	if (percent_text && percent_text[0] >= '0' && percent_text[0] <= '9') {
		percent = atoi(percent_text);
	}
	bool charging = read_battery_charging();

	if (percent < FIRMWARE_MIN_BATTERY_PERCENT && !charging) {
		gui_notify_popup("system_battery_warning");
		return;
	}

	fwupdate_show();
}

static lv_obj_t *auto_switch;

static void auto_check_cb(lv_event_t *e) {
	(void)e;
	config_set_bool("update", "auto_check", lv_obj_has_state(auto_switch, LV_STATE_CHECKED));
	config_save();
}

// ---------------------------------------------------------------------------
// Factory reset
//
// Two confirmations in a row, like iOS and Android. Not a formality: the first
// asks whether to do it, the second says what is lost, and they are separate
// deliberately, because the second only appears after the first has closed, so
// they cannot be tapped through by accident.
// ---------------------------------------------------------------------------

static void factory_second_confirmed(void *user) {
	(void)user;
	// Point of no return: factoryreset_run() does not return, it reboots.
	factoryreset_run();
}

static void factory_first_confirmed(void *user) {
	(void)user;
	confirm_show("system_are_you_sure", "system_reset_confirm_note",
				 "system_reset_2", factory_second_confirmed, NULL);
}

static void factory_clicked_cb(lv_event_t *e) {
	(void)e;
	confirm_show("system_factory_reset", "system_reset_confirm",
				 "system_continue", factory_first_confirmed, NULL);
}

// ---------------------------------------------------------------------------
// microSD card
// ---------------------------------------------------------------------------

// The Adwaita red, from the same palette as the rest of the interface.
#define BAR_RED lv_color_make(224, 27, 36)

// Below this share of free space the bar turns red.
#define SD_LOW_PERCENT 10

static lv_obj_t *sd_value;
static lv_obj_t *sd_bar;

static void sd_refresh(void) {
	if (!sd_value || !sd_bar) {
		return;
	}

	sysinfo_storage_t usage;
	if (!sysinfo_sd_usage(&usage) || !usage.present) {
		lv_label_set_text(sd_value, tr("system_no_card"));
		lv_obj_set_hidden(sd_bar, true);
		return;
	}

	char used[32], total[32], text[160];
	sysinfo_format_size(usage.used, used, sizeof(used));
	sysinfo_format_size(usage.total, total, sizeof(total));
	// A read-only card is worth saying here rather than leaving the user to
	// discover it as five separate features that quietly do nothing.
	if (storage_sd_writable()) {
		snprintf(text, sizeof(text), "%s / %s", used, total);
	} else {
		snprintf(text, sizeof(text), "%s / %s  (%s)", used, total, tr("system_read_only"));
	}
	lv_label_set_text(sd_value, text);

	lv_obj_set_hidden(sd_bar, false);
	lv_bar_set_value(sd_bar, usage.used_percent, LV_ANIM_OFF);

	// Red once free space drops below the threshold. The comparison is integer
	// and multiplies instead of dividing: a percentage computed first would
	// lose exactly the borderline cases, and on a two-terabyte card free * 100
	// still fits comfortably in 64 bits.
	bool low = usage.free * 100 <= usage.total * SD_LOW_PERCENT;
	lv_obj_set_style_bg_color(sd_bar, low ? BAR_RED : theme()->accent, LV_PART_INDICATOR);
}

// ---------------------------------------------------------------------------
// The two versions, and the five taps
//
// As on Android: developer options stay hidden until the build number is tapped
// five times. Not security -- anyone reading this knows how -- but keeping a
// page that serves two people out of everyone else's way.
// ---------------------------------------------------------------------------

#define DEVOPTIONS_TAPS 5

// The tap from which the remaining count is announced. Nothing is said before
// that, or there would be no discovery left.
#define DEVOPTIONS_HINT_FROM 3

static int build_taps;

bool systempage_devoptions_unlocked(void) { return config_get_int("system", "devoptions_unlocked", 0) != 0; }

static void build_tapped_cb(lv_event_t *e) {
	(void)e;

	if (systempage_devoptions_unlocked()) {
		gui_notify_popup("system_devoptions_already_on");
		return;
	}

	build_taps++;
	int missing = DEVOPTIONS_TAPS - build_taps;

	if (missing > 0) {
		if (build_taps >= DEVOPTIONS_HINT_FROM) {
			char text[96];
			snprintf(text, sizeof(text), tr("system_devoptions_countdown"), missing);
			gui_notify_popup(text);
		}
		return;
	}

	config_set_int("system", "devoptions_unlocked", 1);
	config_save();
	build_taps = 0;

	settings_refresh_devoptions();
	gui_notify_popup("system_devoptions_on");
}

// ---------------------------------------------------------------------------
// building the two pages
// ---------------------------------------------------------------------------

// A card with the name on the left and the value on the right, like any other
// row, but not clickable: the versions and the card usage are information, not
// commands. `value_out` receives the right-hand label.
static lv_obj_t *info_row(lv_obj_t *parent, const char *name, lv_obj_t **value_out) {
	lv_obj_t *row = settingsrow_add(parent, name, value_out, NULL, NULL);
	lv_obj_set_clickable(row, false);
	return row;
}

static void sysinfo_loaded_cb(lv_event_t *e) {
	(void)e;
	// Card usage changes while the player runs, so it is re-read on every
	// opening, and the tap counters start over.
	sd_refresh();
	build_taps = 0;
	easteregg_reset();
}

// The usage bar is redrawn with the new palette.
static void refresh_theme(void) { sd_refresh(); }

static void build_sysinfo_page(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(sysinfo_screen, cfg, "system_about");

	// --- device and DAC: two read-only rows ---
	// Both come from system-info.json, which is the one place that knows which
	// player this is; neither goes through tr(), a device name and a silicon
	// part number being the same in every language.
	lv_obj_t *device_value = NULL;
	info_row(container, "system_device", &device_value);
	const char *device = sysinfo_device_name();
	lv_label_set_text(device_value, device[0] ? device : "\xE2\x80\x94");

	lv_obj_t *dac_value = NULL;
	info_row(container, "dac", &dac_value);
	const char *dac = sysinfo_dac_info();
	lv_label_set_text(dac_value, dac[0] ? dac : "\xE2\x80\x94");

	// The serial number, from the SoC efuse: the same one printed on the box
	// ("R3PII" plus the first eight hex digits of the chip id). Not translated,
	// being an identifier.
	lv_obj_t *serial_value = NULL;
	info_row(container, "system_serial_number", &serial_value);
	const char *sn = sysinfo_serial_number();
	lv_label_set_text(serial_value, sn[0] ? sn : "\xE2\x80\x94");

	// --- microSD card: value on the right, bar underneath ---
	lv_obj_t *sd_card = lv_obj_create(container);
	lv_obj_set_width(sd_card, lv_pct(100));
	lv_obj_set_height(sd_card, 116);
	lv_obj_add_style(sd_card, &theme_style_card, 0);
	theme_flat_row(sd_card);
	lv_obj_set_style_radius(sd_card, 12, 0);
	lv_obj_set_style_border_width(sd_card, 0, 0);
	lv_obj_set_style_shadow_width(sd_card, 0, 0);
	lv_obj_set_style_pad_hor(sd_card, 20, 0);
	lv_obj_set_style_pad_ver(sd_card, 16, 0);
	lv_obj_set_scrollable(sd_card, false);
	lv_obj_set_clickable(sd_card, false);

	lv_obj_t *sd_name = lv_label_create(sd_card);
	lv_label_set_text(sd_name, tr("system_sd_card"));
	lv_obj_add_style(sd_name, &theme_style_text, 0);
	lv_obj_set_style_text_font(sd_name, &font_ui_24, 0);
	lv_obj_align(sd_name, LV_ALIGN_TOP_LEFT, 0, 0);

	sd_value = lv_label_create(sd_card);
	lv_obj_add_style(sd_value, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(sd_value, &font_ui_20, 0);
	lv_obj_align(sd_value, LV_ALIGN_TOP_RIGHT, 0, 0);
	lv_label_set_text(sd_value, "");

	sd_bar = lv_bar_create(sd_card);
	lv_obj_set_width(sd_bar, lv_pct(100));
	lv_obj_set_height(sd_bar, 10);
	lv_obj_align(sd_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_bar_set_range(sd_bar, 0, 100);
	lv_obj_set_style_radius(sd_bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
	lv_obj_set_style_bg_color(sd_bar, theme()->text_secondary, LV_PART_MAIN);
	lv_obj_set_style_bg_opa(sd_bar, LV_OPA_40, LV_PART_MAIN);
	lv_obj_set_style_radius(sd_bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(sd_bar, theme()->accent, LV_PART_INDICATOR);

	// --- the two versions ---
	// The system version carries the thank-you (see easteregg.c), so it stays
	// clickable where the rows above it are not.
	lv_obj_t *os_value = NULL;
	lv_obj_t *os_row = settingsrow_add(container, "system_operating_system_version", &os_value, NULL, NULL);
	const char *os = sysinfo_os_version();
	lv_label_set_text(os_value, os[0] ? os : "\xE2\x80\x94"); // em dash
	easteregg_attach(os_row);

	// Five taps reveal the developer options.
	if (sonixpkg_active()) {
		// The SD card package this program belongs to, as the release tags it.
		lv_obj_t *pkg_value = NULL;
		settingsrow_add(container, "system_sonix_version", &pkg_value, NULL, NULL);
		lv_label_set_text(pkg_value, sonixpkg_version());
	}

	lv_obj_t *build_value = NULL;
	settingsrow_add(container, "system_build_number", &build_value, build_tapped_cb, NULL);
	const char *build = sysinfo_build_version();
	lv_label_set_text(build_value, build[0] ? build : "\xE2\x80\x94");

	lv_obj_add_event_cb(sysinfo_screen, sysinfo_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(sysinfo_screen);
	theme_register_refresh(refresh_theme);
}

static lv_obj_t *boot_direct_switch;

static lv_timer_t *boot_direct_wait;
static bool boot_direct_wanted;

// The card is with the computer (USB disk mode): Sonix has unmounted it, so
// the file cannot be written yet. Done here as soon as the card is back.
static void boot_direct_wait_cb(lv_timer_t *t) {
	if (usb_storage_active()) {
		return;
	}
	lv_timer_delete(t);
	boot_direct_wait = NULL;
	bool ok = bootdirect_set(boot_direct_wanted);
	printf("bootdirect: card is back from the computer, switched %s %s\n", boot_direct_wanted ? "on" : "off",
		   ok ? "now" : "FAILED");
	if (boot_direct_switch) {
		if (bootdirect_enabled()) {
			lv_obj_add_state(boot_direct_switch, LV_STATE_CHECKED);
		} else {
			lv_obj_remove_state(boot_direct_switch, LV_STATE_CHECKED);
		}
	}
}

static void boot_direct_cb(lv_event_t *e) {
	(void)e;
	bool on = lv_obj_has_state(boot_direct_switch, LV_STATE_CHECKED);
	printf("bootdirect: switch tapped, now %s\n", on ? "on" : "off");
	if (usb_storage_active()) {
		// Keep the switch where it was put and write the file later.
		printf("bootdirect: card is shared with the computer over USB, waiting for it\n");
		boot_direct_wanted = on;
		if (!boot_direct_wait) {
			boot_direct_wait = lv_timer_create(boot_direct_wait_cb, 1000, NULL);
		}
		toast_plain(tr("system_boot_direct_later"));
		return;
	}
	if (boot_direct_wait) {
		lv_timer_delete(boot_direct_wait);
		boot_direct_wait = NULL;
	}
	if (!bootdirect_set(on)) {
		// The card refused (read-only, full): say why, and show what is
		// really there instead of a switch that silently jumps back.
		char text[256];
		snprintf(text, sizeof(text), tr("system_boot_direct_failed"), bootdirect_last_error());
		toast_error(text);
		if (bootdirect_enabled()) {
			lv_obj_add_state(boot_direct_switch, LV_STATE_CHECKED);
		} else {
			lv_obj_remove_state(boot_direct_switch, LV_STATE_CHECKED);
		}
	}
}

void systempage_init(gui_config_t *cfg) {
	// system-info.json was read at startup, before the display: the simulator
	// sizes its window from the model named in it.
	build_sysinfo_page(cfg);

	lv_obj_t *container = settingsrow_page(systempage_screen, cfg, "system");

	settingsrow_add(container, "system_about", NULL, switch_screen_cb, sysinfo_screen);
	settingsrow_add(container, "cardpage_title", NULL, switch_screen_cb, cardpage_screen);
	// Actions, not pages: settingsrow_action leaves off the chevron.
	if (sonixpkg_active()) {
		// Beside the stock firmware this updates Sonix on the card, never the
		// firmware itself.
		settingsrow_action(container, "system_update_sonix", firmware_clicked_cb, NULL);
		settingsrow_toggle(container, "system_update_auto", &auto_switch, auto_check_cb);
		if (config_get_bool("update", "auto_check", true)) {
			lv_obj_add_state(auto_switch, LV_STATE_CHECKED);
		}
		// Skipping the boot menu: a file on the card that the boot menu reads
		// (bootdirect.h). With a boot menu too old to read it the note says
		// what is missing.
		if (bootdirect_applies()) {
			bool supported = bootdirect_supported();
			settingsrow_toggle(container, "system_boot_direct", &boot_direct_switch, boot_direct_cb);
			// Never greyed out: a check that guessed wrong left the switch
			// stuck off with no way to turn it on. The note says when the
			// boot menu looks too old, and the file does no harm then.
			if (bootdirect_enabled()) {
				lv_obj_add_state(boot_direct_switch, LV_STATE_CHECKED);
			}
			lv_obj_t *note = lv_label_create(container);
			lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
			lv_obj_set_width(note, lv_pct(100));
			lv_obj_add_style(note, &theme_style_text_dim, 0);
			lv_obj_set_style_text_font(note, &font_ui_22, 0);
			lv_label_set_text(note, tr(supported ? "system_boot_direct_note" : "system_boot_direct_old"));
		}
	} else {
		settingsrow_action(container, "system_update_firmware", firmware_clicked_cb, NULL);
	}
	settingsrow_action(container, "system_factory_reset", factory_clicked_cb, NULL);

	switcher_attach_back_gesture(systempage_screen);
}
