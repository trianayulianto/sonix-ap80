#include "ytmsync.h"

#include "streamsync.h"
#include "src/system/core/lang.h"

_Static_assert(YTM_ID_MAX <= STREAMSYNC_JOB_ID_MAX, "playlist id must fit the job");
_Static_assert(YTM_ENTRY_MAX <= STREAMSYNC_ENTRY_MAX, "setVideoId must fit the job");

static int playlists_op(int offset, void *out, int max) {
	(void)offset; // The picker loads the first max editable cards across pages.
	return ytm_editable_playlists(out, max);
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
	.favorites_max = 5000, // 20 KiB of ids on the AP80, not 5000 track structs
	.favorite_track_ids = ytm_favorite_track_ids,
	.favorite_add_track = ytm_favorite_add_track,
	.favorite_remove_track = ytm_favorite_remove_track,
	.favorite_add_album = ytm_favorite_add_album,
	.favorite_remove_album = ytm_favorite_remove_album,
	.user_playlists = playlists_op,
	.playlist_create = ytm_playlist_create,
	.playlist_add_track = ytm_playlist_add_track,
	.playlist_remove_track = ytm_playlist_remove_track,
	.playlist_delete = ytm_playlist_delete,
};

static streamsync_t sync = STREAMSYNC_STATE(&ops);

bool ytmsync_favorites_known(void) { return ytm_logged_in() && streamsync_favorites_known(&sync); }

bool ytmsync_is_favorite(long track_id) { return ytm_logged_in() && streamsync_is_favorite(&sync, track_id); }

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

void ytmsync_playlists_refresh(void (*done)(void)) { streamsync_playlists_refresh(&sync, done); }

bool ytmsync_playlists_known(void) { return ytm_logged_in() && streamsync_playlists_known(&sync); }

int ytmsync_playlists(ytm_playlist_t *out, int max) {
	return ytmsync_playlists_known() ? streamsync_playlists(&sync, out, max) : 0;
}

void ytmsync_playlist_add(const char *playlist_id, long track_id, ytmsync_done_cb done, void *user) {
	streamsync_playlist_add(&sync, playlist_id, track_id, done, user);
}

void ytmsync_playlist_create_with(const char *name, long track_id, ytmsync_done_cb done, void *user) {
	// A restored cache path alone is not a video id. Don't create an empty
	// playlist when we already know the second request cannot be made.
	char video[YTM_ID_MAX];
	if (!ytm_key_for(track_id, video, sizeof(video))) {
		if (done) {
			done(false, tr("ytm_track_without_id"), user);
		}
		return;
	}
	streamsync_playlist_create_with(&sync, name, track_id, done, user);
}

void ytmsync_playlist_remove_track(const char *playlist_id, long track_id, const char *entry_id,
								   ytmsync_done_cb done, void *user) {
	streamsync_playlist_remove_track(&sync, playlist_id, track_id, entry_id, done, user);
}
