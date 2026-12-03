#ifndef STREAMPAGE_ART_H
#define STREAMPAGE_ART_H

#include "lvgl/lvgl.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/streaming/qobuzart.h"

// Row cover art for the provider list pages. The loader has twelve slots and a
// list can hold two hundred rows, so slots are a shared pool, not an assigned
// seat: they go to the visible rows and move to new ones on scroll.
//
// The loader is the Qobuz one, which names cached images by the MD5 of the URL,
// so the services cannot collide even by accident. Each page owns one instance;
// the token that claims the slots is the instance itself.

#define STREAMPAGE_ART_ROWS 200
#define STREAMPAGE_ART_THUMB 60

typedef struct {
	lv_obj_t *list;
	int lead; // rows before the first result (YouTube Music shortcuts)

	lv_obj_t *thumbs[STREAMPAGE_ART_ROWS];
	char cover_url[STREAMPAGE_ART_ROWS][QOBUZART_URL_MAX];
	cover_image_t images[STREAMPAGE_ART_ROWS];
	bool has_image[STREAMPAGE_ART_ROWS];
	bool art_failed[STREAMPAGE_ART_ROWS];

	const char owner; // only its address matters, see qobuzart.h
	int slot_owner[QOBUZART_SLOTS];
	lv_timer_t *timer;
	lv_timer_t *drop_timer;
} streampage_art_t;

void streampage_art_init(streampage_art_t *art);
// Registers the screen loaded/unloaded hooks (drop-after-leave) on `screen`.
void streampage_art_attach(streampage_art_t *art, lv_obj_t *screen);
void streampage_art_set_list(streampage_art_t *art, lv_obj_t *list);
void streampage_art_set_lead(streampage_art_t *art, int lead);

// Called by the row builder for each row that carries a thumbnail.
void streampage_art_note_row(streampage_art_t *art, int index, lv_obj_t *thumb, const char *cover_url);
void streampage_art_request_visible(streampage_art_t *art);
void streampage_art_forget_rows(streampage_art_t *art);

#endif /* STREAMPAGE_ART_H */
