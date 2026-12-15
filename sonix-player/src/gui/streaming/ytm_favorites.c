#include "ytm_favorites.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ytmpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/streaming/ytmsync.h"

typedef struct {
	long track;
	unsigned list, menu;
	lv_obj_t *screen, *anchor;
	bool player, preparing;
	ytm_collection_favorite_t change;
	char title[YTM_TITLE_MAX];
	char error[192];
} action_t;

static unsigned list_serial, menu_serial;
static action_t selection; // One modal menu, but each submitted action owns its reply.

void ytm_favorites_new_list(void) { list_serial++; }

static bool same_view(const action_t *action) {
	return action->screen == lv_screen_active() && action->list == list_serial;
}

static void show_menu(action_t *action);

static void show_result(void *user) {
	action_t action = *(action_t *)user;
	free(user);
	if (action.change.generation != ytm_session_generation()) {
		return;
	}
	bool current = action.track && player_refresh_ytm_favorite(action.track);
	if (!same_view(&action) || (action.preparing && action.menu != menu_serial)) {
		return;
	}
	bool player_open = player_sheet_is_open();
	if (action.error[0]) {
		if (action.player ? current && player_open : !player_open) {
			gui_notify_popup(action.error);
		}
	} else if (action.preparing) {
		if (!player_open && lv_obj_is_valid(action.anchor) && lv_obj_is_visible(action.anchor)) {
			action.preparing = false;
			show_menu(&action);
		}
	} else if (!action.change.want) {
		if (action.anchor) {
			ytmpage_remove_collection(action.anchor, action.change.id, action.change.playlist);
		} else {
			ytmpage_remove_liked(action.track);
		}
	} else if (!action.player && !player_open) {
		toast_success("added_to_favourites");
	}
}

static void finished(bool ok, const char *error, void *user) {
	action_t *action = user;
	if (!ok) {
		const char *fallback = action->preparing ? "ytm_unreadable_reply" : "ytm_change_refused";
		snprintf(action->error, sizeof(action->error), "%s", error && *error ? error : tr(fallback));
	}
	if (!gui_post(show_result, action)) {
		free(action);
	}
}

static void submit(void *user) {
	const action_t *tap = user;
	if (!same_view(tap) || tap->change.generation != ytm_session_generation()) {
		return;
	}
	if (!ytm_logged_in()) {
		gui_notify_popup(tr("ytm_not_signed_in"));
		return;
	}
	action_t *action = malloc(sizeof(*action));
	if (!action) {
		gui_notify_popup(tr("out_of_memory"));
		return;
	}
	*action = *tap;
	if (tap->anchor) {
		ytmsync_collection_favorite(&action->change, action->preparing, finished, action);
	} else {
		ytmsync_favorite_toggle(tap->track, tap->change.want, finished, action);
		player_refresh_ytm_favorite(tap->track);
	}
}

static action_t capture(bool want) {
	return (action_t){.list = list_serial, .screen = lv_screen_active(),
					  .change = {.generation = ytm_session_generation(), .want = want, .oauth = ytm_oauth_logged_in()}};
}

void ytm_favorites_star(long track_id) {
	action_t tap = capture(!ytmsync_is_favorite(track_id));
	tap.track = track_id;
	tap.player = true;
	submit(&tap);
}

static void confirm_remove(void *user) {
	action_t *action = user;
	char message[YTM_TITLE_MAX + 64];
	if (action->change.playlist) {
		snprintf(message, sizeof(message), "%s", action->title);
	} else {
		const char *key = action->anchor ? "will_no_longer_be_one_of_2" : "will_no_longer_be_one_of";
		snprintf(message, sizeof(message), tr(key), action->title);
	}
	confirm_show("remove_from_favourites_2", message, "remove", submit, user);
}

void ytm_confirm_playlist_delete(const char *title, void (*on_delete)(void *), void *user) {
	char message[YTM_TITLE_MAX + 64];
	snprintf(message, sizeof(message), tr("ytm_delete_playlist_confirm_note"), title);
	confirm_show("delete_the_playlist", message, "delete", on_delete, user);
}

static void delete_confirmed(void *user) {
	// The dialog runs its callback on a later tick. Never transfer approval
	// to another row, even on the same screen and account.
	if ((uintptr_t)user != menu_serial || selection.menu != menu_serial ||
		selection.change.playlist_action != YTM_PLAYLIST_OWNED ||
		!lv_obj_is_valid(selection.anchor) || !lv_obj_is_visible(selection.anchor)) {
		return;
	}
	action_t tap = selection;
	tap.change.delete_confirmed = true;
	submit(&tap);
}

static void confirm_delete(void *user) {
	ytm_confirm_playlist_delete(selection.title, delete_confirmed, user);
}

static popover_item_t menu_item(void) {
	if (selection.change.playlist_action == YTM_PLAYLIST_OWNED) {
		return (popover_item_t){.label = "delete_playlist", .action = confirm_delete,
								.user = (void *)(uintptr_t)selection.menu};
	}
	bool want = selection.change.want;
	return (popover_item_t){.label = want ? "medialist_add_to_favourites" : "remove_from_favourites",
							.action = want ? submit : confirm_remove, .user = &selection};
}

void ytm_favorites_menu(popover_item_t *item, const ytm_track_t *track, bool liked_list) {
	selection = capture(!liked_list && !ytmsync_is_favorite(track->id));
	selection.menu = ++menu_serial;
	selection.track = track->id;
	snprintf(selection.title, sizeof(selection.title), "%s", track->title);
	*item = menu_item();
}

static void show_menu(action_t *action) {
	selection = *action;
	popover_item_t item = menu_item();
	popover_show(action->anchor, &item, 1);
}

void ytm_favorites_album(lv_obj_t *anchor, const ytm_album_t *album, bool want) {
	action_t tap = capture(want);
	tap.menu = ++menu_serial;
	tap.anchor = anchor;
	strcpy(tap.title, album->title);
	strcpy(tap.change.id, album->id_text);
	strcpy(tap.change.target, want ? album->audio_id : album->remove_id);
	show_menu(&tap);
}

void ytm_favorites_playlist(lv_obj_t *anchor, const ytm_playlist_t *playlist, bool want) {
	action_t tap = capture(want);
	tap.menu = ++menu_serial;
	tap.anchor = anchor;
	tap.change.playlist = true;
	strcpy(tap.title, playlist->name);
	strcpy(tap.change.id, playlist->id);
	if (tap.change.oauth) {
		// The grid alone cannot distinguish a saved playlist from our own.
		tap.change.owner_only = playlist->owner_only;
		tap.preparing = true;
		submit(&tap);
	} else {
		strcpy(tap.change.target, playlist->id);
		show_menu(&tap);
	}
}
