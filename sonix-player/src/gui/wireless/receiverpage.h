#ifndef RECEIVERPAGE_H
#define RECEIVERPAGE_H

#include <stdbool.h>

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

// The AirPlay and DLNA pages are the same shape: a switch, a quiet provider
// glyph, three metadata lines, a status line and a Wi-Fi row for when there is
// no network. The polling timer and the screen hooks are shared; only the
// provider calls and the status wording differ.

typedef struct receiverpage receiverpage_t;

typedef struct {
	const char *title_key;          // also the toggle's tag
	const lv_image_dsc_t *glyph;
	int poll_ms;
	const char *unavailable_key;

	bool (*available)(void);
	bool (*running)(void);
	bool (*enabled)(void);
	void (*set_enabled)(bool);
	const char *(*name)(void);
	// Optional extra gate before switching on (DLNA re-checks the card).
	bool (*prepare_on)(void);
	void (*refresh)(receiverpage_t *page);
} receiver_ops_t;

struct receiverpage {
	gui_config_t *cfg;
	const receiver_ops_t *ops;
	lv_obj_t *screen;
	lv_obj_t *container;
	lv_obj_t *toggle;
	lv_obj_t *glyph;
	lv_obj_t *title_label;
	lv_obj_t *artist_label;
	lv_obj_t *album_label;
	lv_obj_t *status_label;
	lv_obj_t *wifi_row;
	lv_timer_t *timer;
};

void receiverpage_init(receiverpage_t *page, gui_config_t *cfg, lv_obj_t *screen, const receiver_ops_t *ops);

bool receiverpage_switch_is_on(receiverpage_t *page);
bool receiverpage_wifi_connected(void);
void receiverpage_sync_switch(receiverpage_t *page);
void receiverpage_set_line(lv_obj_t *label, const char *text);
void receiverpage_hide_media(receiverpage_t *page);
void receiverpage_show_media(receiverpage_t *page, const char *title, const char *artist, const char *album);
void receiverpage_show_wifi_row(receiverpage_t *page, bool shown);

#endif /* RECEIVERPAGE_H */
