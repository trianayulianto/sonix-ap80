#include "airplay.h"

#include <stdio.h>
#include <string.h>

#include "lvgl/lvgl.h"

#include "receiverpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/remote/airplay.h"
#include "src/system/core/lang.h"

lv_obj_t *airplay_screen;

#define AP_POLL_MS 400

// The waiting text is HiBy's own, taken from /usr/resource/str/italy/wifi.ini:
// their wording for this exact screen beats inventing a new one.
#define AP_WAIT "airplay_waiting"
#define AP_CONNECTED "connected"
#define AP_UNAVAILABLE "airplay_unavailable"
#define AP_OFF_HELP "airplay_off_note"
#define AP_STARTING "turning_on"

static receiverpage_t page;

static void refresh(receiverpage_t *page) {
	if (!airplay_available()) {
		lv_label_set_text(page->status_label, tr(AP_UNAVAILABLE));
		lv_obj_add_state(page->toggle, LV_STATE_DISABLED);
		receiverpage_hide_media(page);
		receiverpage_show_wifi_row(page, false);
		return;
	}

	if (!receiverpage_wifi_connected()) {
		// The same wording as every other network-dependent page, in the normal
		// text color: this is an instruction, not a footnote.
		lv_label_set_text(page->status_label, tr("enable_wi_fi_first"));
		lv_obj_set_style_text_color(page->status_label, theme()->text_primary, 0);
		lv_obj_add_state(page->toggle, LV_STATE_DISABLED);
		receiverpage_hide_media(page);
		receiverpage_show_wifi_row(page, true);
		return;
	}
	lv_obj_remove_local_style_prop(page->status_label, LV_STYLE_TEXT_COLOR, 0);

	lv_obj_remove_state(page->toggle, LV_STATE_DISABLED);
	receiverpage_show_wifi_row(page, false);

	if (!receiverpage_switch_is_on(page)) {
		lv_label_set_text(page->status_label, tr(AP_OFF_HELP));
		receiverpage_hide_media(page);
		return;
	}

	// On, but shairport takes a moment: sys_server queues the request and only
	// looks at its queue once a second. Until the receiver is really up there
	// is nothing to go looking for on the phone.
	if (!airplay_running()) {
		lv_label_set_text(page->status_label, tr(AP_STARTING));
		receiverpage_hide_media(page);
		return;
	}

	airplay_state_t s;
	airplay_get_state(&s);

	receiverpage_show_media(page, s.title, s.artist, s.album);

	if (s.connected) {
		lv_label_set_text(page->status_label, tr(AP_CONNECTED));
		return;
	}

	// Nothing has claimed the receiver yet. Say what to look for on the phone
	// -- the stock screen just says "wait", which is not much help the first
	// time.
	lv_label_set_text_fmt(page->status_label, "%s\n\xC2\xAB%s\xC2\xBB", tr(AP_WAIT), airplay_name());
}

static const receiver_ops_t ops = {
	.title_key = "airplay",
	.glyph = &icon_airplay_page,
	.poll_ms = AP_POLL_MS,
	.unavailable_key = AP_UNAVAILABLE,
	.available = airplay_available,
	.running = airplay_running,
	.enabled = airplay_get_enabled,
	.set_enabled = airplay_set_enabled,
	.name = airplay_name,
	.prepare_on = NULL,
	.refresh = refresh,
};

void airplay_page_init(gui_config_t *cfg) { receiverpage_init(&page, cfg, airplay_screen, &ops); }
