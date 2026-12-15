#include "ytm_favorites.h"

#include <stdio.h>
#include <stdlib.h>

#include "ytmpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/streaming/ytmsync.h"

typedef struct {
	long id;
	unsigned session, list;
	lv_obj_t *screen;
	bool want, player;
	char error[192];
} action_t;

static unsigned list_serial;
static action_t selection; // One modal menu, but each submitted action owns its reply.
static char selected_title[YTM_TITLE_MAX];

void ytm_favorites_new_list(void) { list_serial++; }

static bool same_view(const action_t *action) {
	return action->screen == lv_screen_active() && action->list == list_serial;
}

static void show_result(void *user) {
	action_t action = *(action_t *)user;
	free(user);
	if (action.session != ytm_session_generation()) {
		return;
	}
	bool current = player_refresh_ytm_favorite(action.id);
	if (!same_view(&action)) {
		return;
	}
	bool player_open = player_sheet_is_open();
	if (action.error[0]) {
		if (action.player ? current && player_open : !player_open) {
			gui_notify_popup(action.error);
		}
	} else if (!action.want) {
		ytmpage_remove_liked(action.id);
	} else if (!action.player && !player_open) {
		toast_success("added_to_favourites");
	}
}

static void finished(bool ok, const char *error, void *user) {
	action_t *action = user;
	if (!ok) {
		snprintf(action->error, sizeof(action->error), "%s", error && *error ? error : tr("ytm_change_refused"));
	}
	if (!gui_post(show_result, action)) {
		free(action);
	}
}

static void toggle(void *user) {
	const action_t *tap = user;
	if (!same_view(tap) || tap->session != ytm_session_generation()) {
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
	ytmsync_favorite_toggle(tap->id, tap->want, finished, action);
	player_refresh_ytm_favorite(tap->id);
}

void ytm_favorites_star(long track_id) {
	action_t tap = {.id = track_id, .session = ytm_session_generation(), .list = list_serial,
					.screen = lv_screen_active(), .want = !ytmsync_is_favorite(track_id), .player = true};
	toggle(&tap);
}

static void confirm_remove(void *user) {
	char message[YTM_TITLE_MAX + 64];
	snprintf(message, sizeof(message), tr("will_no_longer_be_one_of"), selected_title);
	confirm_show("remove_from_favourites_2", message, "remove", toggle, user);
}

void ytm_favorites_menu(popover_item_t *item, const ytm_track_t *track, bool liked_list) {
	selection = (action_t){.id = track->id, .session = ytm_session_generation(), .list = list_serial,
						   .screen = lv_screen_active(), .want = !liked_list && !ytmsync_is_favorite(track->id)};
	snprintf(selected_title, sizeof(selected_title), "%s", track->title);
	item->label = selection.want ? "medialist_add_to_favourites" : "remove_from_favourites";
	item->action = selection.want ? toggle : confirm_remove;
	item->user = &selection;
}
