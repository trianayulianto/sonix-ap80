#include "ytmsync.h"

#include "streamsync.h"

// The YouTube Music face of the generic account writer. Playlists are
// addressed by UUID. The account's playlist list is not exposed here, so the
// generic core gets no fetch/add/create callbacks -- only the delete the page
// already uses.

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
	.favorite_add_track = ytm_favorite_add_track,
	.favorite_remove_track = ytm_favorite_remove_track,
	.favorite_add_album = ytm_favorite_add_album,
	.favorite_remove_album = ytm_favorite_remove_album,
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

void ytmsync_album_favorite(const char *album_id, bool want, ytmsync_done_cb done, void *user) {
	streamsync_album_favorite(&sync, album_id, want, done, user);
}

void ytmsync_playlist_remove(const char *playlist_id, ytmsync_done_cb done, void *user) {
	streamsync_playlist_remove(&sync, playlist_id, done, user);
}
