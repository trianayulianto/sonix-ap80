#include "streamsync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/lang.h"
#include "src/system/core/utils.h"

// ---------------------------------------------------------------------------
// the mirror
// ---------------------------------------------------------------------------

bool streamsync_favorites_known(streamsync_t *sync) {
	pthread_mutex_lock(&sync->lock);
	bool known = sync->favorites_loaded;
	pthread_mutex_unlock(&sync->lock);
	return known;
}

bool streamsync_is_favorite(streamsync_t *sync, long track_id) {
	if (track_id <= 0) {
		return false;
	}
	pthread_mutex_lock(&sync->lock);
	if (track_id == sync->optimistic_id) {
		bool want = sync->optimistic_want;
		pthread_mutex_unlock(&sync->lock);
		return want;
	}
	bool found = false;
	for (int i = 0; i < sync->favorites_count && !found; i++) {
		found = sync->favorites[i] == track_id;
	}
	pthread_mutex_unlock(&sync->lock);
	return found;
}

// Call with the lock held.
static void mirror_set_locked(streamsync_t *sync, long track_id, bool on) {
	for (int i = 0; i < sync->favorites_count; i++) {
		if (sync->favorites[i] != track_id) {
			continue;
		}
		if (!on) {
			sync->favorites_count--;
			memmove(sync->favorites + i, sync->favorites + i + 1, (sync->favorites_count - i) * sizeof(long));
		}
		return;
	}
	if (on && sync->ops->favorite_set_track) {
		// Keep newest first. Displace the oldest only after a successful write.
		if (sync->favorites_count < STREAMSYNC_FAVORITES_MAX) {
			sync->favorites_count++;
		}
		memmove(sync->favorites + 1, sync->favorites, (sync->favorites_count - 1) * sizeof(long));
		sync->favorites[0] = track_id;
	} else if (on && sync->favorites_count < STREAMSYNC_FAVORITES_MAX) {
		sync->favorites[sync->favorites_count++] = track_id;
	}
}

static void mirror_set(streamsync_t *sync, long track_id, bool on) {
	pthread_mutex_lock(&sync->lock);
	mirror_set_locked(sync, track_id, on);
	pthread_mutex_unlock(&sync->lock);
}

void streamsync_forget(streamsync_t *sync) {
	pthread_mutex_lock(&sync->lock);
	sync->favorites_count = 0;
	sync->favorites_loaded = false;
	sync->optimistic_id = 0;
	sync->playlists_count = 0;
	sync->playlists_loaded = false;
	pthread_mutex_unlock(&sync->lock);
}

// ---------------------------------------------------------------------------
// the worker
//
// One thread, one queue slot. New jobs replace pending jobs except for
// session-bound favourites, whose completion callbacks own state. A job already
// running is always finished -- aborting a request that writes to the account
// halfway through would leave its state unknown.
// ---------------------------------------------------------------------------

static void do_favorites_load(streamsync_t *sync, const streamsync_job_t *job) {
	long ids[STREAMSYNC_FAVORITES_MAX];
	int count = sync->ops->favorite_track_ids(ids, STREAMSYNC_FAVORITES_MAX);
	if (count < 0) {
		printf("%s: favorites not read: %s\n", sync->ops->label, sync->ops->last_error());
		return;
	}
	if (count > STREAMSYNC_FAVORITES_MAX) {
		count = STREAMSYNC_FAVORITES_MAX;
	}

	pthread_mutex_lock(&sync->lock);
	if (sync->ops->session_generation && sync->ops->session_generation() != job->generation) {
		pthread_mutex_unlock(&sync->lock);
		return;
	}
	memcpy(sync->favorites, ids, sizeof(long) * (size_t)count);
	sync->favorites_count = count;
	sync->favorites_loaded = true;
	pthread_mutex_unlock(&sync->lock);

	printf("%s: %d favorite tracks\n", sync->ops->label, count);
	if (job->changed) {
		job->changed();
	}
}

static void do_favorite_toggle(streamsync_t *sync, const streamsync_job_t *job) {
	bool ok;
	if (sync->ops->favorite_set_track) {
		ok = sync->ops->favorite_set_track(job->track_id, job->want, job->generation);
		pthread_mutex_lock(&sync->lock);
		if (job->generation == sync->ops->session_generation()) {
			sync->optimistic_id = 0;
			if (ok) {
				mirror_set_locked(sync, job->track_id, job->want);
			}
		} else {
			ok = false;
		}
		pthread_mutex_unlock(&sync->lock);
	} else {
		ok = job->want ? sync->ops->favorite_add_track(job->track_id) : sync->ops->favorite_remove_track(job->track_id);
		if (!ok) {
			mirror_set(sync, job->track_id, !job->want);
		}
	}
	if (job->done) {
		job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
	}
}

static void do_playlists_load(streamsync_t *sync, const streamsync_job_t *job) {
	if (!sync->ops->user_playlists || sync->ops->playlist_size == 0 || sync->ops->playlists_max <= 0) {
		return;
	}

	size_t bytes = sync->ops->playlist_size * (size_t)sync->ops->playlists_max;
	void *got = malloc(bytes);
	if (!got) {
		return;
	}
	int count = sync->ops->user_playlists(0, got, sync->ops->playlists_max);
	if (count < 0) {
		printf("%s: playlists not read: %s\n", sync->ops->label, sync->ops->last_error());
		free(got);
		return;
	}
	if (count > sync->ops->playlists_max) {
		count = sync->ops->playlists_max;
	}

	pthread_mutex_lock(&sync->lock);
	if (!sync->playlists) {
		sync->playlists = malloc(bytes);
	}
	if (sync->playlists) {
		memcpy(sync->playlists, got, sync->ops->playlist_size * (size_t)count);
		sync->playlists_count = count;
		sync->playlists_loaded = true;
	}
	pthread_mutex_unlock(&sync->lock);

	free(got);
	if (job->changed) {
		job->changed();
	}
}

static void do_playlist_add(streamsync_t *sync, const streamsync_job_t *job) {
	bool ok = sync->ops->playlist_add_track && sync->ops->playlist_add_track(job->playlist_id, job->track_id);
	if (job->done) {
		job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
	}
}

static void do_playlist_create(streamsync_t *sync, const streamsync_job_t *job) {
	// The new playlist's id comes back here: without it there is nowhere to put
	// the track, since the id cannot be guessed.
	char id[STREAMSYNC_JOB_ID_MAX] = {0};
	bool ok = sync->ops->playlist_create && sync->ops->playlist_create(job->name, id, sizeof(id));
	if (ok && job->track_id > 0 && sync->ops->playlist_add_track) {
		ok = sync->ops->playlist_add_track(id, job->track_id);
	}
	if (ok) {
		// The cached list is one playlist out of date; force a reload so the
		// picker shows the new one next time it opens.
		pthread_mutex_lock(&sync->lock);
		sync->playlists_loaded = false;
		pthread_mutex_unlock(&sync->lock);
	}
	if (job->done) {
		job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
	}
}

static void do_album_favorite(streamsync_t *sync, const streamsync_job_t *job) {
	bool ok = job->want ? sync->ops->favorite_add_album(job->album_id) : sync->ops->favorite_remove_album(job->album_id);
	if (job->done) {
		job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
	}
}

static void do_playlist_remove(streamsync_t *sync, const streamsync_job_t *job) {
	bool ok = sync->ops->playlist_delete && sync->ops->playlist_delete(job->playlist_id);
	if (ok) {
		pthread_mutex_lock(&sync->lock);
		sync->playlists_loaded = false; // the cached list still holds the deleted one
		pthread_mutex_unlock(&sync->lock);
	}
	if (job->done) {
		job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
	}
}

static void run_job(streamsync_t *sync, const streamsync_job_t *job) {
	switch (job->kind) {
	case STREAMSYNC_JOB_FAVORITES_LOAD:
		do_favorites_load(sync, job);
		break;
	case STREAMSYNC_JOB_FAVORITE_TOGGLE:
		do_favorite_toggle(sync, job);
		break;
	case STREAMSYNC_JOB_PLAYLISTS_LOAD:
		do_playlists_load(sync, job);
		break;
	case STREAMSYNC_JOB_PLAYLIST_ADD:
		do_playlist_add(sync, job);
		break;
	case STREAMSYNC_JOB_PLAYLIST_CREATE:
		do_playlist_create(sync, job);
		break;
	case STREAMSYNC_JOB_ALBUM_FAVORITE:
		do_album_favorite(sync, job);
		break;
	case STREAMSYNC_JOB_COLLECTION_FAVORITE: {
		bool ok = sync->ops->collection_favorite && sync->ops->collection_favorite(job->selection, job->prepare);
		if (job->done) {
			job->done(ok, ok ? NULL : sync->ops->last_error(), job->user);
		}
		break;
	}
	case STREAMSYNC_JOB_PLAYLIST_REMOVE:
		do_playlist_remove(sync, job);
		break;
	default:
		break;
	}
}

static void *worker_main(void *arg) {
	streamsync_t *sync = arg;
	thread_be_background(sync->ops->thread_name);

	for (;;) {
		pthread_mutex_lock(&sync->job_lock);
		while (!sync->have_pending) {
			pthread_cond_wait(&sync->job_ready, &sync->job_lock);
		}
		streamsync_job_t job = sync->pending;
		sync->have_pending = false;
		pthread_mutex_unlock(&sync->job_lock);

		run_job(sync, &job);
	}
	return NULL;
}

static void submit(streamsync_t *sync, const streamsync_job_t *job) {
	pthread_mutex_lock(&sync->job_lock);
	if (!sync->worker_started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, worker_main, sync) != 0) {
			goto refused;
		}
		pthread_detach(thread);
		sync->worker_started = true;
	}
	if (sync->have_pending && (sync->pending.kind == STREAMSYNC_JOB_COLLECTION_FAVORITE ||
			(sync->ops->favorite_set_track && sync->pending.kind == STREAMSYNC_JOB_FAVORITE_TOGGLE))) {
		goto refused;
	}
	if (sync->ops->favorite_set_track) {
		pthread_mutex_lock(&sync->lock);
		if (sync->optimistic_id && (job->kind == STREAMSYNC_JOB_FAVORITE_TOGGLE ||
									job->kind == STREAMSYNC_JOB_FAVORITES_LOAD)) {
			pthread_mutex_unlock(&sync->lock);
			goto refused;
		}
		if (job->kind == STREAMSYNC_JOB_FAVORITE_TOGGLE) {
			sync->optimistic_id = job->track_id;
			sync->optimistic_want = job->want;
		}
		pthread_mutex_unlock(&sync->lock);
	}
	sync->pending = *job;
	sync->have_pending = true;
	pthread_cond_signal(&sync->job_ready);
	pthread_mutex_unlock(&sync->job_lock);
	return;

refused:
	pthread_mutex_unlock(&sync->job_lock);
	if (job->done) {
		job->done(false, tr("cannot_start_the_request"), job->user);
	}
}

// ---------------------------------------------------------------------------
// public face
// ---------------------------------------------------------------------------

void streamsync_favorites_refresh(streamsync_t *sync, void (*done)(void)) {
	if (!sync->ops->logged_in() || streamsync_favorites_known(sync)) {
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_FAVORITES_LOAD, .changed = done};
	if (sync->ops->session_generation) {
		job.generation = sync->ops->session_generation();
	}
	submit(sync, &job);
}

void streamsync_favorite_toggle(streamsync_t *sync, long track_id, bool want, streamsync_done_cb done, void *user) {
	if (track_id <= 0) {
		if (done) {
			done(false, tr(sync->ops->msg_track_without_id), user);
		}
		return;
	}

	streamsync_job_t job = {
		.kind = STREAMSYNC_JOB_FAVORITE_TOGGLE, .track_id = track_id, .want = want, .done = done, .user = user};
	if (sync->ops->favorite_set_track) {
		job.generation = sync->ops->session_generation();
	} else {
		mirror_set(sync, track_id, want);
	}
	submit(sync, &job);
}

void streamsync_playlist_add(streamsync_t *sync, const char *playlist_id, long track_id, streamsync_done_cb done,
			     void *user) {
	if (!sync->ops->numeric_playlist_ids && (!playlist_id || !playlist_id[0])) {
		if (done) {
			done(false, tr(sync->ops->msg_playlist_without_id), user);
		}
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_PLAYLIST_ADD, .track_id = track_id, .done = done, .user = user};
	snprintf(job.playlist_id, (size_t)sync->ops->id_max, "%s", playlist_id ? playlist_id : "");
	submit(sync, &job);
}

void streamsync_playlist_create_with(streamsync_t *sync, const char *name, long track_id, streamsync_done_cb done,
				     void *user) {
	streamsync_job_t job = {
		.kind = STREAMSYNC_JOB_PLAYLIST_CREATE, .track_id = track_id, .done = done, .user = user};
	snprintf(job.name, sizeof(job.name), "%s", name ? name : "");
	submit(sync, &job);
}

void streamsync_album_favorite(streamsync_t *sync, const char *album_id, bool want, streamsync_done_cb done,
			       void *user) {
	if (!album_id || !album_id[0]) {
		if (done) {
			done(false, tr(sync->ops->msg_album_without_id), user);
		}
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_ALBUM_FAVORITE, .want = want, .done = done, .user = user};
	snprintf(job.album_id, (size_t)sync->ops->id_max, "%s", album_id);
	submit(sync, &job);
}

void streamsync_collection_favorite(streamsync_t *sync, void *selection, bool prepare,
									streamsync_done_cb done, void *user) {
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_COLLECTION_FAVORITE, .selection = selection,
							.prepare = prepare, .done = done, .user = user};
	submit(sync, &job);
}

void streamsync_playlist_remove(streamsync_t *sync, const char *playlist_id, streamsync_done_cb done, void *user) {
	if (!sync->ops->numeric_playlist_ids && (!playlist_id || !playlist_id[0])) {
		if (done) {
			done(false, tr(sync->ops->msg_playlist_without_id), user);
		}
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_PLAYLIST_REMOVE, .done = done, .user = user};
	snprintf(job.playlist_id, (size_t)sync->ops->id_max, "%s", playlist_id ? playlist_id : "");
	submit(sync, &job);
}

void streamsync_playlists_refresh(streamsync_t *sync, void (*done)(void)) {
	if (!sync->ops->logged_in()) {
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_PLAYLISTS_LOAD, .changed = done};
	submit(sync, &job);
}

bool streamsync_playlists_known(streamsync_t *sync) {
	pthread_mutex_lock(&sync->lock);
	bool known = sync->playlists_loaded;
	pthread_mutex_unlock(&sync->lock);
	return known;
}

int streamsync_playlists(streamsync_t *sync, void *out, int max) {
	if (!out || max <= 0 || !sync->ops->playlist_size) {
		return 0;
	}
	pthread_mutex_lock(&sync->lock);
	if (!sync->playlists) {
		pthread_mutex_unlock(&sync->lock);
		return 0;
	}
	int count = sync->playlists_count < max ? sync->playlists_count : max;
	memcpy(out, sync->playlists, sync->ops->playlist_size * (size_t)count);
	pthread_mutex_unlock(&sync->lock);
	return count;
}
