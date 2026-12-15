#include "ytm_login_page.h"

#include <string.h>

#include "ytmpage.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/spinner.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"

// The timer only submits one poll at a time. The streaming worker is free
// between polls and never sleeps waiting for the phone.
static void (*submit_step)(ytm_signin_step_t, int);
static lv_obj_t *login_screen, *login_hint, *login_qr, *login_url, *login_code;
static lv_obj_t *login_spin, *login_message, *login_retry, *note;
static lv_timer_t *timer;
static bool importing, polling;
static int serial, elapsed, expires, next_poll;

static void login_set_visible(lv_obj_t *widget, bool visible) {
	if (widget) {
		lv_obj_set_hidden(widget, !visible);
	}
}

static void stop(void) {
	serial++;
	ytm_login_cancel();
	if (timer) {
		lv_timer_delete(timer);
		timer = NULL;
	}
	polling = false;
	login_set_visible(login_qr, false);
	login_set_visible(login_code, false);
	login_set_visible(login_url, false);
	login_set_visible(login_spin, false);
}

static void failed(const char *why) {
	stop();
	lv_label_set_text(login_message, why);
	login_set_visible(login_hint, importing);
	login_set_visible(login_message, true);
	login_set_visible(login_retry, true);
}

static void tick(lv_timer_t *t) {
	(void)t;
	if (++elapsed >= expires) {
		failed(tr("ytm_the_code_has_expired"));
	} else if (!polling && elapsed >= next_poll) {
		polling = true;
		submit_step(YTM_POLL, serial);
	}
}

void ytm_login_page_result(int request, ytm_signin_step_t step, const ytm_login_t *code,
						   ytm_login_state_t state, const char *error) {
	if (request != serial) {
		return;
	}
	if (error[0]) {
		failed(error);
	} else if (step == YTM_CODE) {
		bool qr = login_qr && lv_qrcode_update(login_qr, code->verification_url,
											   (uint32_t)strlen(code->verification_url)) == LV_RESULT_OK;
		lv_label_set_text(login_hint, qr ? tr("ytm_login_qr_note") : tr("ytm_login_address_note"));
		lv_label_set_text(login_code, code->user_code);
		lv_label_set_text(login_url, code->verification_url);
		login_set_visible(login_qr, qr);
		login_set_visible(login_url, !qr);
		login_set_visible(login_code, true);
		elapsed = 0;
		expires = code->expires_secs;
		next_poll = code->interval_secs;
		timer = lv_timer_create(tick, 1000, NULL);
	} else if (step == YTM_IMPORT || state == YTM_LOGIN_OK) {
		stop();
		switch_screen(ytm_screen);
		toast_success("signed_in");
	} else if (state == YTM_LOGIN_PENDING) {
		polling = false;
		next_poll = elapsed + code->interval_secs;
	} else {
		failed(state == YTM_LOGIN_EXPIRED ? tr("ytm_the_code_has_expired") : tr("ytm_sign_in_failed"));
	}
}

static void start(void) {
	stop();
	lv_label_set_text(login_hint, importing ? tr("ytm_login_note") : tr("ytm_asking_code"));
	lv_label_set_text(lv_obj_get_child(login_retry, 0), importing ? tr("ytm_login_check") : tr("ytm_ask_for_a_new_code"));
	login_set_visible(login_hint, true);
	login_set_visible(note, !importing);
	login_set_visible(login_spin, true);
	login_set_visible(login_message, false);
	login_set_visible(login_retry, false);
	submit_step(importing ? YTM_IMPORT : YTM_CODE, serial);
}

void ytm_login_page_open(lv_event_t *e) {
	importing = lv_event_get_user_data(e) != NULL;
	switch_screen(login_screen);
	start();
}

static void login_retry_cb(lv_event_t *e) {
	(void)e;
	if (!switcher_back_drag_active()) {
		start();
	}
}

static void login_unloaded_cb(lv_event_t *e) {
	(void)e;
	stop();
}

static void paint_login(void) {
	if (!login_url) {
		return;
	}
	lv_obj_set_style_text_color(login_url, theme()->accent, 0);
	lv_obj_set_style_text_color(login_code, theme()->text_primary, 0);
	lv_obj_set_style_bg_color(login_retry, theme()->accent, 0);
	lv_obj_set_style_text_color(lv_obj_get_child(login_retry, 0), lv_color_white(), 0);
}

void ytm_login_page_init(gui_config_t *cfg, void (*submit)(ytm_signin_step_t, int)) {
	submit_step = submit;
	login_screen = lv_obj_create(NULL);
	lv_obj_add_style(login_screen, &theme_style_screen, 0);

	settingsrow_title(login_screen, cfg, "ytm_sign_in_to_ytm");
	int top = settingsrow_content_top(cfg);

	// A single centred column: there is nothing to touch here except the retry
	// button, and everything on it has to be readable from a distance with a
	// phone in hand.
	lv_obj_t *box = lv_obj_create(login_screen);
	lv_obj_set_size(box, cfg->screen_width - 2 * cfg->padding, LV_SIZE_CONTENT);
	lv_obj_align(box, LV_ALIGN_TOP_MID, 0, top + 8);
	lv_obj_set_style_bg_opa(box, 0, 0);
	lv_obj_set_style_border_width(box, 0, 0);
	lv_obj_set_style_pad_all(box, 0, 0);
	lv_obj_set_style_pad_row(box, 10, 0);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	login_hint = lv_label_create(box);
	lv_label_set_long_mode(login_hint, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(login_hint, lv_pct(100));
	lv_obj_set_style_text_align(login_hint, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(login_hint, &theme_style_text, 0);
	lv_obj_set_style_text_font(login_hint, &font_ui_20, 0);
	lv_label_set_text(login_hint, "");

	// As on main, encode the verification URL; the code is printed separately.
	login_qr = lv_qrcode_create(box);
	if (login_qr) {
		lv_qrcode_set_size(login_qr, cfg->screen_height >= 640 ? 180 : 130);
		lv_qrcode_set_dark_color(login_qr, lv_color_black());
		lv_qrcode_set_light_color(login_qr, lv_color_white());
		lv_obj_set_style_border_color(login_qr, lv_color_white(), 0);
		lv_obj_set_style_border_width(login_qr, 12, 0);
		lv_obj_set_style_bg_color(login_qr, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(login_qr, LV_OPA_COVER, 0);
	}

	// The written URL stays as a fallback, shown only when the QR could not be
	// generated. A login flow that cannot start because a library refused,
	// with no other way in, would be a dead end.
	login_url = lv_label_create(box);
	lv_label_set_long_mode(login_url, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(login_url, lv_pct(100));
	lv_obj_set_style_text_align(login_url, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(login_url, &font_ui_26, 0);
	lv_label_set_text(login_url, "");

	// The code below, bold and on one line: the fallback for anyone who cannot
	// scan the QR, read from a distance while typing on a phone. LONG_CLIP and
	// not WRAP -- codes broken in half are worse than five small
	// letters -- and the extra letter spacing keeps adjacent characters from
	// being confused while copying.
	login_code = lv_label_create(box);
	lv_label_set_long_mode(login_code, LV_LABEL_LONG_CLIP);
	lv_obj_set_style_text_font(login_code, &font_ui_36_bold, 0);
	lv_obj_set_style_text_letter_space(login_code, 2, 0);
	lv_label_set_text(login_code, "");

	login_spin = spinner_create(box, &icon_loader_small);

	login_message = lv_label_create(box);
	lv_label_set_long_mode(login_message, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(login_message, lv_pct(100));
	lv_obj_set_style_text_align(login_message, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(login_message, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(login_message, &font_ui_20, 0);
	lv_label_set_text(login_message, "");

	login_retry = lv_btn_create(box);
	lv_obj_set_size(login_retry, LV_SIZE_CONTENT, 56);
	lv_obj_set_style_pad_hor(login_retry, 22, 0);
	lv_obj_set_style_radius(login_retry, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(login_retry, 0, 0);
	lv_obj_set_style_border_width(login_retry, 0, 0);
	lv_obj_add_event_cb(login_retry, login_retry_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *retry_label = lv_label_create(login_retry);
	lv_label_set_text(retry_label, tr("ytm_ask_for_a_new_code"));
	lv_obj_set_style_text_font(retry_label, &font_ui_20, 0);
	lv_obj_center(retry_label);

	login_set_visible(login_url, false);
	login_set_visible(login_code, false);
	login_set_visible(login_spin, false);
	login_set_visible(login_message, false);
	login_set_visible(login_retry, false);

	note = lv_label_create(box);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(note, cfg->screen_width - 2 * cfg->padding);
	lv_obj_set_style_margin_top(note, 4, 0);
	lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, &font_ui_18, 0);
	lv_label_set_text(note, tr("ytm_login_privacy_note"));

	paint_login();
	theme_register_refresh(paint_login);
	lv_obj_add_event_cb(login_screen, login_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
	switcher_attach_back_gesture(login_screen);
}
