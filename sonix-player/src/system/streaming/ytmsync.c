#include "ytmsync.h"

#include "streamsync.h"

// The YouTube Music face of the generic account writer. Playlists are
// addressed by UUID. The account's playlist list is not exposed here, so the
// generic core gets no fetch/add/create callbacks -- only the delete the page
// already uses.

static bool collection_favorite(void *selection, bool prepare) {
	ytm_collection_favorite_t *action = selection;
	if (!prepare && action->delete_confirmed) {
		return ytm_playlist_delete_confirmed(action);
	}
	return prepare ? ytm_collection_favorite_prepare(selection) : ytm_collection_favorite_set(selection);
}

static const streamsync_ops_t ops = {
	.label = "ytmsync",
	.thread_name = "ytm sync",
	.id_max = YTM_ID_MAX,
	.playlist_size = sizeof(ytm_playlist_t),
	.playlists_max = YTMSYNC_PLAYLISTS_MAX,
	.numeric_playlist_ids = false,
	.msg_track_without_id = "ytm_track_without_id",
	.msg_playlist_without_id = "ytm_playlist_without_id",
	.msg_album_without_id = "ytm_album_without_id",
	.last_error = ytm_last_error,
	.logged_in = ytm_logged_in,
	.favorite_track_ids = ytm_favorite_track_ids,
	.session_generation = ytm_session_generation,
	.favorite_set_track = ytm_favorite_set_track,
	.collection_favorite = collection_favorite,
	.playlist_delete = ytm_playlist_delete,
};

static streamsync_t sync = STREAMSYNC_STATE(&ops);

bool ytmsync_favorites_known(void) { return streamsync_favorites_known(&sync); }

bool ytmsync_is_favorite(long track_id) { return streamsync_is_favorite(&sync, track_id); }

void ytmsync_forget(void) { streamsync_forget(&sync); }

void ytmsync_favorites_refresh(void (*done)(void)) { streamsync_favorites_refresh(&sync, done); }

void ytmsync_favorite_toggle(long track_id, bool want, ytmsync_done_cb done, void *user) {
	streamsync_favorite_toggle(&sync, track_id, want, done, user);
}

void ytmsync_collection_favorite(ytm_collection_favorite_t *action, bool prepare, ytmsync_done_cb done, void *user) {
	streamsync_collection_favorite(&sync, action, prepare, done, user);
}

void ytmsync_playlist_remove(const char *playlist_id, ytmsync_done_cb done, void *user) {
	streamsync_playlist_remove(&sync, playlist_id, done, user);
}
