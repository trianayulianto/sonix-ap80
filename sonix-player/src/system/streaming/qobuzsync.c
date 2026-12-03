#include "qobuzsync.h"

#include <stdio.h>
#include <stdlib.h>

#include "streamsync.h"

// The Qobuz face of the generic account writer. Qobuz playlists are addressed
// by number; the worker carries ids as strings for the other providers, so the
// conversions stay here and the public API stays numeric.

// The album-id buffer the old worker used; kept so the truncation point does
// not move.
#define QOBUZ_SYNC_ID_MAX 40

static int playlists_op(int offset, void *out, int max) {
	return qobuz_user_playlists(offset, out, max);
}

static bool add_track_op(const char *playlist_id, long track_id) {
	return qobuz_playlist_add_track(strtol(playlist_id, NULL, 10), track_id);
}

static bool create_op(const char *name, char *out_id, size_t out_size) {
	long id = 0;
	bool ok = qobuz_playlist_create(name, &id);
	if (ok && out_id) {
		snprintf(out_id, out_size, "%ld", id);
	}
	return ok;
}

static bool delete_op(const char *playlist_id) {
	return qobuz_playlist_delete(strtol(playlist_id, NULL, 10));
}

static const streamsync_ops_t ops = {
	.label = "qobuzsync",
	.thread_name = "qobuz sync",
	.id_max = QOBUZ_SYNC_ID_MAX,
	.playlist_size = sizeof(qobuz_playlist_t),
	.playlists_max = QOBUZSYNC_PLAYLISTS_MAX,
	.numeric_playlist_ids = true,
	.msg_track_without_id = "qobuz_track_without_id",
	.msg_playlist_without_id = NULL,
	.msg_album_without_id = "qobuz_album_without_id",
	.last_error = qobuz_last_error,
	.logged_in = qobuz_logged_in,
	.favorite_track_ids = qobuz_favorite_track_ids,
	.favorite_add_track = qobuz_favorite_add_track,
	.favorite_remove_track = qobuz_favorite_remove_track,
	.favorite_add_album = qobuz_favorite_add_album,
	.favorite_remove_album = qobuz_favorite_remove_album,
	.user_playlists = playlists_op,
	.playlist_add_track = add_track_op,
	.playlist_create = create_op,
	.playlist_delete = delete_op,
};

static streamsync_t sync = STREAMSYNC_STATE(&ops);

bool qobuzsync_favorites_known(void) { return streamsync_favorites_known(&sync); }

bool qobuzsync_is_favorite(long track_id) { return streamsync_is_favorite(&sync, track_id); }

void qobuzsync_forget(void) { streamsync_forget(&sync); }

void qobuzsync_favorites_refresh(void (*done)(void)) { streamsync_favorites_refresh(&sync, done); }

void qobuzsync_favorite_toggle(long track_id, bool want, qobuzsync_done_cb done, void *user) {
	streamsync_favorite_toggle(&sync, track_id, want, done, user);
}

void qobuzsync_playlist_add(long playlist_id, long track_id, qobuzsync_done_cb done, void *user) {
	char id[STREAMSYNC_JOB_ID_MAX];
	snprintf(id, sizeof(id), "%ld", playlist_id);
	streamsync_playlist_add(&sync, id, track_id, done, user);
}

void qobuzsync_playlist_create_with(const char *name, long track_id, qobuzsync_done_cb done, void *user) {
	streamsync_playlist_create_with(&sync, name, track_id, done, user);
}

void qobuzsync_album_favorite(const char *album_id, bool want, qobuzsync_done_cb done, void *user) {
	streamsync_album_favorite(&sync, album_id, want, done, user);
}

void qobuzsync_playlist_remove(long playlist_id, qobuzsync_done_cb done, void *user) {
	char id[STREAMSYNC_JOB_ID_MAX];
	snprintf(id, sizeof(id), "%ld", playlist_id);
	streamsync_playlist_remove(&sync, id, done, user);
}

void qobuzsync_playlists_refresh(void (*done)(void)) { streamsync_playlists_refresh(&sync, done); }

bool qobuzsync_playlists_known(void) { return streamsync_playlists_known(&sync); }

int qobuzsync_playlists(qobuz_playlist_t *out, int max) { return streamsync_playlists(&sync, out, max); }
