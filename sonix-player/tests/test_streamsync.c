// Host test for the generic account writer. The provider calls are stubs, so
// this exercises the mirror, the pending queue and the job order without a
// network: the sequence the old per-provider files implemented.

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "src/system/streaming/streamsync.h"

// The two platform calls streamsync.c uses.
void thread_be_background(const char *name) { (void)name; }
const char *tr(const char *text) { return text; }

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int done_count;
static int changed_count;
static bool last_ok;
static char last_error[128];

static void done_cb(bool ok, const char *error, void *user) {
	(void)user;
	pthread_mutex_lock(&m);
	last_ok = ok;
	snprintf(last_error, sizeof(last_error), "%s", error ? error : "");
	done_count++;
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&m);
}

static void changed_cb(void) {
	pthread_mutex_lock(&m);
	changed_count++;
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&m);
}

static void wait_for(int *counter) {
	pthread_mutex_lock(&m);
	while (*counter == 0) {
		pthread_cond_wait(&cv, &m);
	}
	(*counter)--;
	pthread_mutex_unlock(&m);
}

// --- the stubbed provider --------------------------------------------------

typedef struct {
	int number;
} row_t;

// Hold a request in flight so optimistic assertions never race the worker.
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static bool toggle_ok = true;
static int load_calls;
static int favorite_ids[4] = {11, 22, 33, 44};
static int favorite_add_calls;
static int favorite_remove_calls;
static long last_track;
static int create_calls;
static int add_track_calls;
static int delete_calls;
static char last_playlist_id[64];

static int stub_favorite_track_ids(long *out, int max) {
	pthread_mutex_lock(&gate);
	load_calls++;
	pthread_mutex_unlock(&gate);
	int count = 4;
	if (count > max) {
		count = max;
	}
	for (int i = 0; i < count; i++) {
		out[i] = favorite_ids[i];
	}
	return count;
}

static bool stub_favorite_add_track(long track_id) {
	pthread_mutex_lock(&gate);
	favorite_add_calls++;
	pthread_mutex_unlock(&gate);
	last_track = track_id;
	return toggle_ok;
}

static bool stub_favorite_remove_track(long track_id) {
	favorite_remove_calls++;
	last_track = track_id;
	return toggle_ok;
}

static bool stub_favorite_add_album(const char *album_id) {
	(void)album_id;
	return toggle_ok;
}

static bool stub_favorite_remove_album(const char *album_id) {
	(void)album_id;
	return toggle_ok;
}

static const char *stub_last_error(void) { return "boom"; }
static bool stub_logged_in(void) { return true; }

static int stub_user_playlists(int offset, void *out, int max) {
	(void)offset;
	row_t *rows = out;
	int count = 2;
	if (count > max) {
		count = max;
	}
	for (int i = 0; i < count; i++) {
		rows[i].number = i + 1;
	}
	return count;
}

static bool stub_playlist_add_track(const char *playlist_id, long track_id) {
	add_track_calls++;
	last_track = track_id;
	snprintf(last_playlist_id, sizeof(last_playlist_id), "%s", playlist_id);
	return true;
}

static bool stub_playlist_create(const char *name, char *out_id, size_t out_size) {
	create_calls++;
	snprintf(out_id, out_size, "created-%s", name);
	return true;
}

static bool stub_playlist_delete(const char *playlist_id) {
	delete_calls++;
	snprintf(last_playlist_id, sizeof(last_playlist_id), "%s", playlist_id);
	return true;
}

static const streamsync_ops_t ops = {
	.label = "test",
	.thread_name = "test sync",
	.id_max = 40,
	.playlist_size = sizeof(row_t),
	.playlists_max = 8,
	.numeric_playlist_ids = false,
	.msg_track_without_id = "track_without_id",
	.msg_playlist_without_id = "playlist_without_id",
	.msg_album_without_id = "album_without_id",
	.last_error = stub_last_error,
	.logged_in = stub_logged_in,
	.favorites_max = 4,
	.favorite_track_ids = stub_favorite_track_ids,
	.favorite_add_track = stub_favorite_add_track,
	.favorite_remove_track = stub_favorite_remove_track,
	.favorite_add_album = stub_favorite_add_album,
	.favorite_remove_album = stub_favorite_remove_album,
	.user_playlists = stub_user_playlists,
	.playlist_add_track = stub_playlist_add_track,
	.playlist_create = stub_playlist_create,
	.playlist_delete = stub_playlist_delete,
};

static streamsync_t sync = STREAMSYNC_STATE(&ops);

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                         \
			printf("test_streamsync: FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
			return 1;                                                                                      \
		}                                                                                                      \
	} while (0)

int main(void) {
	// The mirror arrives once, then answers without the network.
	CHECK(!streamsync_favorites_known(&sync));
	streamsync_favorites_refresh(&sync, changed_cb);
	wait_for(&changed_count);
	CHECK(streamsync_favorites_known(&sync));
	CHECK(streamsync_is_favorite(&sync, 22));
	CHECK(!streamsync_is_favorite(&sync, 99));

	// A failed toggle puts the optimistic mirror entry back.
	toggle_ok = false;
	CHECK(streamsync_is_favorite(&sync, 77) == false);
	pthread_mutex_lock(&gate);
	streamsync_favorite_toggle(&sync, 77, true, done_cb, NULL);
	CHECK(streamsync_is_favorite(&sync, 77)); // filled before the request
	pthread_mutex_unlock(&gate);
	wait_for(&done_count);
	CHECK(!last_ok);
	CHECK(strcmp(last_error, "boom") == 0);
	CHECK(!streamsync_is_favorite(&sync, 77));
	CHECK(favorite_add_calls == 1);

	// A successful toggle keeps it.
	toggle_ok = true;
	streamsync_favorite_toggle(&sync, 88, true, done_cb, NULL);
	wait_for(&done_count);
	CHECK(last_ok);
	CHECK(streamsync_is_favorite(&sync, 88));
	CHECK(favorite_add_calls == 2);

	// Create-with-track: the new id is used for the add, and the cached list is
	// invalidated.
	streamsync_playlist_create_with(&sync, "Mix", 55, done_cb, NULL);
	wait_for(&done_count);
	CHECK(last_ok);
	CHECK(create_calls == 1);
	CHECK(add_track_calls == 1);
	CHECK(strcmp(last_playlist_id, "created-Mix") == 0);
	CHECK(last_track == 55);
	CHECK(!streamsync_playlists_known(&sync));

	// Refresh stores the provider records byte for byte.
	streamsync_playlists_refresh(&sync, changed_cb);
	wait_for(&changed_count);
	CHECK(streamsync_playlists_known(&sync));
	row_t rows[8];
	memset(rows, 0, sizeof(rows));
	CHECK(streamsync_playlists(&sync, rows, 8) == 2);
	CHECK(rows[0].number == 1 && rows[1].number == 2);

	// A string-id provider refuses an empty id before reaching the worker.
	streamsync_playlist_add(&sync, "", 5, done_cb, NULL);
	wait_for(&done_count);
	CHECK(!last_ok);
	CHECK(strcmp(last_error, "playlist_without_id") == 0);
	CHECK(add_track_calls == 1);

	// Delete goes through, and drops the cached list.
	streamsync_playlist_remove(&sync, "pl-1", done_cb, NULL);
	wait_for(&done_count);
	CHECK(last_ok);
	CHECK(delete_calls == 1);
	CHECK(strcmp(last_playlist_id, "pl-1") == 0);
	CHECK(!streamsync_playlists_known(&sync));

	// Forget clears the mirror.
	streamsync_forget(&sync);
	CHECK(!streamsync_favorites_known(&sync));
	CHECK(!streamsync_is_favorite(&sync, 88));

	// A star refresh can still be loading when several more taps arrive.
	// Repeated polling must neither submit extra reads nor erase any writes.
	pthread_mutex_lock(&gate);
	streamsync_favorites_refresh(&sync, NULL);
	streamsync_favorite_toggle(&sync, 22, false, done_cb, NULL);
	streamsync_playlist_add(&sync, "pl-2", 22, done_cb, NULL);
	streamsync_favorite_toggle(&sync, 77, true, done_cb, NULL);
	streamsync_favorites_refresh(&sync, changed_cb);
	CHECK(!streamsync_is_favorite(&sync, 22));
	CHECK(streamsync_is_favorite(&sync, 77));
	pthread_mutex_unlock(&gate);
	wait_for(&changed_count);
	for (int i = 0; i < 3; i++) {
		wait_for(&done_count);
	}
	CHECK(load_calls == 2 && favorite_add_calls == 3 && favorite_remove_calls == 1);
	CHECK(add_track_calls == 2 && !strcmp(last_playlist_id, "pl-2"));
	CHECK(!streamsync_is_favorite(&sync, 22) && streamsync_is_favorite(&sync, 77));

	// With four slots full, successive likes displace the oldest, not one another.
	streamsync_favorite_toggle(&sync, 55, true, done_cb, NULL);
	streamsync_favorite_toggle(&sync, 66, true, done_cb, NULL);
	wait_for(&done_count);
	wait_for(&done_count);
	CHECK(streamsync_is_favorite(&sync, 55) && streamsync_is_favorite(&sync, 66));
	CHECK(streamsync_is_favorite(&sync, 77) && !streamsync_is_favorite(&sync, 44));

	// Logout invalidates a running job and discards queued writes, not the
	// first job that belongs to the new account.
	pthread_mutex_lock(&gate);
	streamsync_favorite_toggle(&sync, 99, true, done_cb, NULL);
	streamsync_playlist_add(&sync, "old", 99, done_cb, NULL);
	streamsync_forget(&sync);
	streamsync_playlist_add(&sync, "new", 11, done_cb, NULL);
	pthread_mutex_unlock(&gate);
	wait_for(&done_count);
	CHECK(!streamsync_is_favorite(&sync, 99));
	CHECK(add_track_calls == 3 && !strcmp(last_playlist_id, "new"));

	printf("test_streamsync: ok\n");
	return 0;
}
