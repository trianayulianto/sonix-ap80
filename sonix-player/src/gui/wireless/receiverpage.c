#include "receiverpage.h"

#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/lang.h"
#include "src/system/net/wifi.h"

static void hide(lv_obj_t *obj) { lv_obj_set_hidden(obj, true); }
static void show(lv_obj_t *obj) { lv_obj_set_hidden(obj, false); }

bool receiverpage_switch_is_on(receiverpage_t *page) { return lv_obj_has_state(page->toggle, LV_STATE_CHECKED); }

bool receiverpage_wifi_connected(void) {
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
}

void receiverpage_sync_switch(receiverpage_t *page) {
	if (page->ops->enabled() && page->ops->available()) {
		lv_obj_add_state(page->toggle, LV_STATE_CHECKED);
	} else {
		lv_obj_remove_state(page->toggle, LV_STATE_CHECKED);
	}
}

// A metadata line: shown with its text, or taken out of the layout entirely.
void receiverpage_set_line(lv_obj_t *label, const char *text) {
	if (!text || text[0] == '\0') {
		hide(label);
		return;
	}
	scrolltext_set(label, text);
	show(label);
}

void receiverpage_hide_media(receiverpage_t *page) {
	hide(page->glyph);
	hide(page->title_label);
	hide(page->artist_label);
	hide(page->album_label);
}

void receiverpage_show_media(receiverpage_t *page, const char *title, const char *artist, const char *album) {
	show(page->glyph);
	receiverpage_set_line(page->title_label, title);
	receiverpage_set_line(page->artist_label, artist);
	receiverpage_set_line(page->album_label, album);
}

void receiverpage_show_wifi_row(receiverpage_t *page, bool shown) { lv_obj_set_hidden(page->wifi_row, !shown); }

static void toggle_changed_cb(lv_event_t *e) {
	receiverpage_t *page = lv_event_get_user_data(e);
	bool on = receiverpage_switch_is_on(page);

	if (on && !page->ops->available()) {
		lv_obj_remove_state(page->toggle, LV_STATE_CHECKED);
		gui_notify_popup(page->ops->unavailable_key);
		return;
	}
	if (on && !receiverpage_wifi_connected()) {
		lv_obj_remove_state(page->toggle, LV_STATE_CHECKED);
		gui_notify_popup("enable_wi_fi_first");
		return;
	}
	if (on && page->ops->prepare_on && !page->ops->prepare_on()) {
		return;
	}

	page->ops->set_enabled(on);
	page->ops->refresh(page);
}

static void poll_cb(lv_timer_t *timer) {
	receiverpage_t *page = lv_timer_get_user_data(timer);

	page->ops->refresh(page);

	if (!receiverpage_switch_is_on(page)) {
		return;
	}

	// The network went away under a running receiver: there is nothing left
	// for a sender to reach the player on.
	if (!receiverpage_wifi_connected()) {
		lv_obj_remove_state(page->toggle, LV_STATE_CHECKED);
		page->ops->set_enabled(false);
		page->ops->refresh(page);
	}
}

static void switched_elsewhere_cb(lv_event_t *e) {
	receiverpage_t *page = lv_event_get_user_data(e);
	receiverpage_sync_switch(page);
	page->ops->refresh(page);
}

static void screen_loaded_cb(lv_event_t *e) {
	receiverpage_t *page = lv_event_get_user_data(e);

	receiverpage_set_line(page->title_label, "");
	receiverpage_set_line(page->artist_label, "");
	receiverpage_set_line(page->album_label, "");

	// The switch says what the receiver is doing, not what it was doing last
	// time this page was open.
	receiverpage_sync_switch(page);

	page->ops->refresh(page);
	lv_timer_resume(page->timer);
	lv_timer_ready(page->timer);
}

// Leaving the page stops the redraw, not the receiver: the switch owns that
// state, the page is only where it lives.
static void screen_unloaded_cb(lv_event_t *e) {
	receiverpage_t *page = lv_event_get_user_data(e);
	lv_timer_pause(page->timer);
}

static void wifi_row_cb(lv_event_t *e) {
	(void)e;
	switch_screen(wifisettings_screen);
}

void receiverpage_init(receiverpage_t *page, gui_config_t *cfg, lv_obj_t *screen, const receiver_ops_t *ops) {
	page->cfg = cfg;
	page->ops = ops;
	page->screen = screen;

	page->container = settingsrow_page(screen, cfg, ops->title_key);

	settingsrow_toggle(page->container, ops->title_key, &page->toggle, NULL);
	lv_obj_add_event_cb(page->toggle, toggle_changed_cb, LV_EVENT_VALUE_CHANGED, page);

	// No artwork: the receiver has one job and a picture of the last track is
	// not part of it. What is left is the section's own glyph, quiet enough to
	// read as a mark rather than a control.
	page->glyph = lv_image_create(page->container);
	lv_image_set_src(page->glyph, ops->glyph);
	lv_obj_add_style(page->glyph, &theme_style_icon, 0);
	lv_obj_set_style_image_opa(page->glyph, LV_OPA_40, 0);
	lv_obj_set_style_margin_top(page->glyph, 40, 0);
	lv_obj_set_style_margin_bottom(page->glyph, 28, 0);
	lv_obj_set_style_align(page->glyph, LV_ALIGN_CENTER, 0);

	page->title_label = lv_label_create(page->container);
	lv_obj_set_width(page->title_label, lv_pct(100));
	lv_obj_add_style(page->title_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(page->title_label, &font_ui_26, 0);
	lv_obj_set_style_text_align(page->title_label, LV_TEXT_ALIGN_CENTER, 0);
	scrolltext_apply(page->title_label);

	page->artist_label = lv_label_create(page->container);
	lv_obj_set_width(page->artist_label, lv_pct(100));
	lv_obj_add_style(page->artist_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(page->artist_label, &font_ui_22, 0);
	lv_obj_set_style_text_align(page->artist_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_top(page->artist_label, 6, 0);
	scrolltext_apply(page->artist_label);

	page->album_label = lv_label_create(page->container);
	lv_obj_set_width(page->album_label, lv_pct(100));
	lv_obj_add_style(page->album_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(page->album_label, &font_ui_20, 0);
	lv_obj_set_style_text_align(page->album_label, LV_TEXT_ALIGN_CENTER, 0);
	scrolltext_apply(page->album_label);

	page->status_label = lv_label_create(page->container);
	lv_obj_set_width(page->status_label, lv_pct(100));
	lv_label_set_long_mode(page->status_label, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(page->status_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(page->status_label, &font_ui_20, 0);
	lv_obj_set_style_text_align(page->status_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_hor(page->status_label, 4, 0);
	lv_obj_set_style_pad_top(page->status_label, 14, 0);

	// The same row as the Wi-Fi transfer page: the notice says what is missing,
	// the Wi-Fi settings row leads to where it gets fixed.
	page->wifi_row = settingsrow_add(page->container, "wi_fi_settings", NULL, wifi_row_cb, NULL);
	lv_obj_set_style_margin_top(page->wifi_row, 16, 0);
	hide(page->wifi_row);

	page->timer = lv_timer_create(poll_cb, ops->poll_ms, page);
	lv_timer_pause(page->timer);

	lv_obj_add_event_cb(screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, page);
	lv_obj_add_event_cb(screen, switched_elsewhere_cb, LV_EVENT_REFRESH, page);
	lv_obj_add_event_cb(screen, screen_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, page);

	ops->refresh(page);
}
