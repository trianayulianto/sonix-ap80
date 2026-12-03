#include "streampage_art.h"

#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"

// Two hundred rows of 60x60 is 1.4 MB, held until the list is rebuilt, so the
// pictures are given back a while after the page is left. Not the moment it is
// left: tapping a track goes to the player and coming straight back is the
// ordinary way to use this page, and freeing on the way out would re-read and
// re-decode a dozen pictures every time a track is played.
#define ART_DROP_DELAY_MS 20000

static bool any_pending(streampage_art_t *art) {
	for (int i = 0; i < QOBUZART_SLOTS; i++) {
		if (art->slot_owner[i] >= 0) {
			return true;
		}
	}
	return false;
}

static void art_wake(streampage_art_t *art) {
	if (art->timer) {
		lv_timer_resume(art->timer);
	}
}

static void release_slot(streampage_art_t *art, int slot) {
	if (slot < 0 || slot >= QOBUZART_SLOTS) {
		return;
	}
	qobuzart_release(&art->owner, slot);
	art->slot_owner[slot] = -1;
}

static void art_request_visible(streampage_art_t *art);

// Finished thumbnails are collected here periodically, in the same shape as the
// local cover loader: the thread works, the list draws, and whatever is ready
// appears on the next pass.
static void art_poll_cb(lv_timer_t *timer) {
	streampage_art_t *art = lv_timer_get_user_data(timer);
	bool freed = false;
	if (!any_pending(art)) {
		lv_timer_pause(timer); // nothing in flight: art_wake() resumes it
		return;
	}

	for (int slot = 0; slot < QOBUZART_SLOTS; slot++) {
		int row = art->slot_owner[slot];
		if (row < 0 || row >= STREAMPAGE_ART_ROWS || !art->thumbs[row]) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		if (!qobuzart_take(&art->owner, slot, &image, &finished)) {
			if (finished) {
				art->art_failed[row] = true; // failed: never ask again
				freed = true;
				art->slot_owner[slot] = -1; // nothing to show: slot back to the pool
			}
			continue;
		}

		cover_free(&art->images[row]);
		art->images[row] = image;
		art->has_image[row] = true;
		// The grey note placeholder was recoloured by the theme; a real cover
		// must keep its own colours or it becomes a solid square.
		lv_obj_remove_style(art->thumbs[row], &theme_style_icon, 0);
		lv_obj_set_style_image_recolor_opa(art->thumbs[row], LV_OPA_TRANSP, 0);
		lv_obj_set_style_radius(art->thumbs[row], 6, 0);
		lv_obj_set_style_clip_corner(art->thumbs[row], true, 0);
		lv_image_set_src(art->thumbs[row], &art->images[row].dsc);

		// Served: the slot returns to the pool for the next row.
		art->slot_owner[slot] = -1;
		freed = true;
	}

	// A freed slot must be handed out again immediately. There are more rows
	// than slots, so art_request_visible() serves what it can and returns;
	// without this pass the rows beyond the twelfth would only be asked for
	// again on the next scroll, and never at all if the last scroll happened
	// while every slot was busy.
	if (freed) {
		art_request_visible(art);
	}
}

// Requests covers for the visible rows plus a margin above and below, so slow
// scrolling finds them already there. Called on fill and on every scroll.
static void art_request_visible(streampage_art_t *art) {
	if (!art->list) {
		return;
	}

	int32_t view_top = lv_obj_get_scroll_y(art->list);
	int32_t view_height = lv_obj_get_height(art->list);
	int32_t margin = view_height / 2;

	uint32_t children = lv_obj_get_child_count(art->list);
	for (uint32_t c = (uint32_t)art->lead; c < children; c++) {
		int row = (int)c - art->lead;
		if (row >= STREAMPAGE_ART_ROWS) {
			break;
		}
		if (!art->thumbs[row] || art->has_image[row] || art->art_failed[row] || !art->cover_url[row][0]) {
			continue;
		}

		lv_obj_t *widget = lv_obj_get_child(art->list, (int32_t)c);
		int32_t y = lv_obj_get_y(widget);
		int32_t h = lv_obj_get_height(widget);
		if (y + h < view_top - margin || y > view_top + view_height + margin) {
			continue; // too far away to be worth a request
		}

		// Already queued for this row?
		bool queued = false;
		for (int slot = 0; slot < QOBUZART_SLOTS && !queued; slot++) {
			queued = art->slot_owner[slot] == row;
		}
		if (queued) {
			continue;
		}

		int free_slot = -1;
		for (int slot = 0; slot < QOBUZART_SLOTS && free_slot < 0; slot++) {
			if (art->slot_owner[slot] < 0) {
				free_slot = slot;
			}
		}
		if (free_slot < 0) {
			return; // all busy: the rest on the next pass
		}

		art->slot_owner[free_slot] = row;
		art_wake(art);
		qobuzart_request(&art->owner, free_slot, art->cover_url[row], STREAMPAGE_ART_THUMB);
	}
}

void streampage_art_request_visible(streampage_art_t *art) { art_request_visible(art); }

void streampage_art_set_list(streampage_art_t *art, lv_obj_t *list) { art->list = list; }

void streampage_art_set_lead(streampage_art_t *art, int lead) { art->lead = lead; }

void streampage_art_note_row(streampage_art_t *art, int index, lv_obj_t *thumb, const char *cover_url) {
	if (index < 0 || index >= STREAMPAGE_ART_ROWS) {
		return;
	}
	art->thumbs[index] = thumb;
	snprintf(art->cover_url[index], sizeof(art->cover_url[0]), "%s", cover_url);
}

// The rows all go at once (lv_obj_clean): the pointers have to be forgotten
// first, or the thumbnail pass writes to dead objects.
void streampage_art_forget_rows(streampage_art_t *art) {
	for (int slot = 0; slot < QOBUZART_SLOTS; slot++) {
		release_slot(art, slot);
	}
	for (int row = 0; row < STREAMPAGE_ART_ROWS; row++) {
		art->thumbs[row] = NULL;
		art->cover_url[row][0] = '\0';
		art->has_image[row] = false;
		art->art_failed[row] = false;
		cover_free(&art->images[row]);
	}
}

// Gives the decoded thumbnails back without taking the list apart. Not
// forget_rows(): that one is only safe because an lv_obj_clean() follows it
// immediately, so the widgets pointing at the freed pixels are destroyed before
// anything can draw them. Here the rows survive, so every widget goes back to
// the grey note first.
//
// art_failed is deliberately NOT cleared: a cover that would not download still
// will not, and clearing it would send the same failing requests again at every
// visit.
static void art_drop_pictures(streampage_art_t *art) {
	for (int slot = 0; slot < QOBUZART_SLOTS; slot++) {
		release_slot(art, slot);
	}
	for (int row = 0; row < STREAMPAGE_ART_ROWS; row++) {
		if (art->thumbs[row] && art->has_image[row]) {
			lv_image_set_src(art->thumbs[row], &icon_music2);
			lv_obj_add_style(art->thumbs[row], &theme_style_icon, 0);
			lv_obj_set_style_image_recolor_opa(art->thumbs[row], LV_OPA_COVER, 0);
			lv_obj_set_style_clip_corner(art->thumbs[row], false, 0);
			lv_obj_set_style_radius(art->thumbs[row], 0, 0);
		}
		art->has_image[row] = false;
		cover_free(&art->images[row]);
	}
}

static void art_drop_cb(lv_timer_t *timer) {
	streampage_art_t *art = lv_timer_get_user_data(timer);
	lv_timer_pause(timer);
	art_drop_pictures(art);

	// And back to the kernel, not merely back to the arena. A thumbnail is
	// 7200 bytes, well under the 96 kB mmap threshold main.c sets, so the
	// thumbnails come out of the heap rather than out of their own mappings and
	// freeing them alone leaves the arena holding the space.
	malloc_trim(0);
}

static void list_loaded_cb(lv_event_t *e) {
	streampage_art_t *art = lv_event_get_user_data(e);
	if (art->drop_timer) {
		lv_timer_pause(art->drop_timer); // back before the wait ran out
	}
	if (!art->list) {
		return; // the screen exists before the page inside it does
	}
	// Whatever was given back while the page was away is asked for again. Free
	// when nothing was dropped: every row still holding its picture is skipped.
	art_wake(art);
	lv_obj_update_layout(art->list);
	art_request_visible(art);
}

static void list_unloaded_cb(lv_event_t *e) {
	streampage_art_t *art = lv_event_get_user_data(e);
	if (art->drop_timer) {
		lv_timer_reset(art->drop_timer);
		lv_timer_resume(art->drop_timer);
	}
}

void streampage_art_attach(streampage_art_t *art, lv_obj_t *screen) {
	lv_obj_add_event_cb(screen, list_loaded_cb, LV_EVENT_SCREEN_LOADED, art);
	lv_obj_add_event_cb(screen, list_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, art);
}

void streampage_art_init(streampage_art_t *art) {
	for (int i = 0; i < QOBUZART_SLOTS; i++) {
		art->slot_owner[i] = -1;
	}
	art->timer = lv_timer_create(art_poll_cb, 120, art);
	lv_timer_pause(art->timer);
	art->drop_timer = lv_timer_create(art_drop_cb, ART_DROP_DELAY_MS, art);
	lv_timer_pause(art->drop_timer);
}
