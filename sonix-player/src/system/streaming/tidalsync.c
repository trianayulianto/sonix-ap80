#include "tidalsync.h"

#include "streamsync.h"

// The Tidal face of the generic account writer. Playlists are addressed by
// UUID, so the id travels as the string it already is.

static int playlists_op(int offset, void *out, int max) {
	return tidal_user_playlists(offset, out, max);
}

static const streamsync_ops_t ops = {
	.label = "tidalsync",
	.thread_name = "tidal sync",
	.id_max = TIDAL_ID_MAX,
	.playlist_size = sizeof(tidal_playlist_t),
	.playlists_max = TIDALSYNC_PLAYLISTS_MAX,
	.numeric_playlist_ids = false,
	.msg_track_without_id = "tidal_track_without_id",
	.msg_playlist_without_id = "tidal_playlist_without_id",
	.msg_album_without_id = "tidal_album_without_id",
	.last_error = tidal_last_error,
	.logged_in = tidal_logged_in,
	.favorite_track_ids = tidal_favorite_track_ids,
	.favorite_add_track = tidal_favorite_add_track,
	.favorite_remove_track = tidal_favorite_remove_track,
	.favorite_add_album = tidal_favorite_add_album,
	.favorite_remove_album = tidal_favorite_remove_album,
	.user_playlists = playlists_op,
	.playlist_add_track = tidal_playlist_add_track,
	.playlist_create = tidal_playlist_create,
	.playlist_delete = tidal_playlist_delete,
};

static streamsync_t sync = STREAMSYNC_STATE(&ops);

bool tidalsync_favorites_known(void) { return streamsync_favorites_known(&sync); }

bool tidalsync_is_favorite(long track_id) { return streamsync_is_favorite(&sync, track_id); }

void tidalsync_forget(void) { streamsync_forget(&sync); }

void tidalsync_favorites_refresh(void (*done)(void)) { streamsync_favorites_refresh(&sync, done); }

void tidalsync_favorite_toggle(long track_id, bool want, tidalsync_done_cb done, void *user) {
	streamsync_favorite_toggle(&sync, track_id, want, done, user);
}

void tidalsync_playlist_add(const char *playlist_id, long track_id, tidalsync_done_cb done, void *user) {
	streamsync_playlist_add(&sync, playlist_id, track_id, done, user);
}

void tidalsync_playlist_create_with(const char *name, long track_id, tidalsync_done_cb done, void *user) {
	streamsync_playlist_create_with(&sync, name, track_id, done, user);
}

void tidalsync_album_favorite(const char *album_id, bool want, tidalsync_done_cb done, void *user) {
	streamsync_album_favorite(&sync, album_id, want, done, user);
}

void tidalsync_playlist_remove(const char *playlist_id, tidalsync_done_cb done, void *user) {
	streamsync_playlist_remove(&sync, playlist_id, done, user);
}

void tidalsync_playlists_refresh(void (*done)(void)) { streamsync_playlists_refresh(&sync, done); }

bool tidalsync_playlists_known(void) { return streamsync_playlists_known(&sync); }

int tidalsync_playlists(tidal_playlist_t *out, int max) { return streamsync_playlists(&sync, out, max); }
