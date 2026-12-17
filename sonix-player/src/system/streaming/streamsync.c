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

static int favorites_limit(const streamsync_t *sync) {
	return sync->ops->favorites_max > 0 ? sync->ops->favorites_max : STREAMSYNC_FAVORITES_MAX;
}

bool streamsync_is_favorite(streamsync_t *sync, long track_id) {
	if (track_id <= 0) {
		return false;
	}
	pthread_mutex_lock(&sync->lock);
	// Overlay pending taps on the last confirmed state. A refresh arriving
	// while a tap waits cannot undo it; failure simply removes the overlay.
	for (int i = sync->job_count - 1; i >= 0; i--) {
		const streamsync_job_t *job = &sync->jobs[i];
		if (job->kind == STREAMSYNC_JOB_FAVORITE_TOGGLE && job->track_id == track_id) {
			bool want = job->want;
			pthread_mutex_unlock(&sync->lock);
			return want;
		}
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
			memmove(sync->favorites + i, sync->favorites + i + 1, (size_t)(sync->favorites_count - i) * sizeof(long));
		}
		return;
	}
	if (on) {
		int limit = favorites_limit(sync);
		if (!sync->favorites) {
			sync->favorites = malloc(sizeof(long) * (size_t)limit);
		}
		if (sync->favorites) {
			// Newest first: a second addition to a full mirror must not
			// evict the track that was just starred.
			if (sync->favorites_count < limit) {
				sync->favorites_count++;
			}
			memmove(sync->favorites + 1, sync->favorites, (size_t)(sync->favorites_count - 1) * sizeof(long));
			sync->favorites[0] = track_id;
		}
	}
}

void streamsync_forget(streamsync_t *sync) {
	pthread_mutex_lock(&sync->lock);
	sync->generation++;
	sync->job_count = 0;
	free(sync->favorites);
	sync->favorites = NULL;
	free(sync->playlists);
	sync->playlists = NULL;
	sync->favorites_count = 0;
	sync->favorites_loaded = false;
	sync->playlists_count = 0;
	sync->playlists_loaded = false;
	pthread_mutex_unlock(&sync->lock);
}

// The worker keeps the active job in the queue until it commits its result.
// No network call or GUI callback holds the lock. An old session's response
// must not populate a new account's mirror or consume its first job.
static void run_job(streamsync_t *sync, streamsync_job_t *job, unsigned generation) {
	const streamsync_ops_t *ops = sync->ops;
	bool ok = false, created = false;
	long *ids = NULL;
	void *rows = NULL;
	int count = -1;
	switch (job->kind) {
	case STREAMSYNC_JOB_FAVORITES_LOAD: {
		int limit = favorites_limit(sync);
		ids = malloc(sizeof(long) * (size_t)limit);
		if (ids) {
			count = ops->favorite_track_ids(ids, limit);
		}
		ok = count >= 0 && count <= limit;
		break;
	}
	case STREAMSYNC_JOB_PLAYLISTS_LOAD:
		if (ops->user_playlists && ops->playlist_size && ops->playlists_max > 0) {
			rows = malloc(ops->playlist_size * (size_t)ops->playlists_max);
			if (rows) {
				count = ops->user_playlists(0, rows, ops->playlists_max);
			}
			ok = count >= 0 && count <= ops->playlists_max;
		}
		break;
	case STREAMSYNC_JOB_FAVORITE_TOGGLE:
		ok = job->want ? ops->favorite_add_track(job->track_id) : ops->favorite_remove_track(job->track_id);
		break;
	case STREAMSYNC_JOB_ALBUM_FAVORITE:
		ok = job->want ? ops->favorite_add_album(job->album_id) : ops->favorite_remove_album(job->album_id);
		break;
	case STREAMSYNC_JOB_PLAYLIST_ADD:
		ok = ops->playlist_add_track && ops->playlist_add_track(job->playlist_id, job->track_id);
		break;
	case STREAMSYNC_JOB_PLAYLIST_REMOVE_TRACK:
		ok = ops->playlist_remove_track && ops->playlist_remove_track(job->playlist_id, job->track_id, job->entry_id);
		break;
	case STREAMSYNC_JOB_PLAYLIST_CREATE: {
		char id[STREAMSYNC_JOB_ID_MAX] = {0};
		created = ops->playlist_create && ops->playlist_create(job->name, id, sizeof(id));
		ok = created;
		if (created && job->track_id > 0) {
			pthread_mutex_lock(&sync->lock);
			bool current = generation == sync->generation;
			pthread_mutex_unlock(&sync->lock);
			ok = current && ops->playlist_add_track && ops->playlist_add_track(id, job->track_id);
		}
		break;
	}
	case STREAMSYNC_JOB_PLAYLIST_REMOVE:
		ok = ops->playlist_delete && ops->playlist_delete(job->playlist_id);
		break;
	default:
		break;
	}

	pthread_mutex_lock(&sync->lock);
	bool current = generation == sync->generation;
	if (current) {
		if (ok && ids) {
			free(sync->favorites);
			sync->favorites = ids;
			ids = NULL;
			sync->favorites_count = count;
			sync->favorites_loaded = true;
		} else if (ok && rows) {
			free(sync->playlists);
			sync->playlists = rows;
			rows = NULL;
			sync->playlists_count = count;
			sync->playlists_loaded = true;
		} else if (ok && job->kind == STREAMSYNC_JOB_FAVORITE_TOGGLE) {
			mirror_set_locked(sync, job->track_id, job->want);
		} else if (created || (ok && job->kind == STREAMSYNC_JOB_PLAYLIST_REMOVE) ||
				   (ok && job->kind == STREAMSYNC_JOB_PLAYLIST_REMOVE_TRACK)) {
			sync->playlists_loaded = false;
		}
		job->changed = sync->jobs[0].changed; // a later poll may have supplied the first callback
		sync->job_count--;
		memmove(sync->jobs, sync->jobs + 1, sizeof(sync->jobs[0]) * (size_t)sync->job_count);
	}
	pthread_mutex_unlock(&sync->lock);
	free(ids);
	free(rows);
	if (!current) {
		return;
	}
	if (job->done) {
		job->done(ok, ok ? NULL : ops->last_error(), job->user);
	} else if (job->changed && (ok || job->kind == STREAMSYNC_JOB_PLAYLISTS_LOAD)) {
		job->changed();
	} else if (!ok) {
		printf("%s: load failed: %s\n", ops->label, ops->last_error());
	}
}

static void *worker_main(void *arg) {
	streamsync_t *sync = arg;
	thread_be_background(sync->ops->thread_name);
	for (;;) {
		pthread_mutex_lock(&sync->lock);
		while (!sync->job_count) {
			pthread_cond_wait(&sync->job_ready, &sync->lock);
		}
		streamsync_job_t job = sync->jobs[0];
		unsigned generation = sync->generation;
		pthread_mutex_unlock(&sync->lock);
		run_job(sync, &job, generation);
	}
	return NULL;
}

static void submit(streamsync_t *sync, const streamsync_job_t *job) {
	pthread_mutex_lock(&sync->lock);
	// A repaint can ask again while the first read is still in flight.
	// Coalesce reads, never overwrite a pending account write with one.
	if (job->kind == STREAMSYNC_JOB_FAVORITES_LOAD && sync->favorites_loaded) {
		pthread_mutex_unlock(&sync->lock);
		return;
	}
	if (job->kind == STREAMSYNC_JOB_FAVORITES_LOAD || job->kind == STREAMSYNC_JOB_PLAYLISTS_LOAD) {
		for (int i = 0; i < sync->job_count; i++) {
			if (sync->jobs[i].kind == job->kind) {
				if (!sync->jobs[i].changed) {
					sync->jobs[i].changed = job->changed;
				}
				pthread_mutex_unlock(&sync->lock);
				return;
			}
		}
	}
	if (!sync->worker_started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, worker_main, sync) == 0) {
			pthread_detach(thread);
			sync->worker_started = true;
		}
	}
	if (!sync->worker_started || sync->job_count == STREAMSYNC_JOBS) {
		pthread_mutex_unlock(&sync->lock);
		if (job->done) {
			job->done(false, tr("cannot_start_the_request"), job->user);
		} else if (job->changed && job->kind == STREAMSYNC_JOB_PLAYLISTS_LOAD) {
			job->changed();
		}
		return;
	}
	sync->jobs[sync->job_count++] = *job;
	pthread_cond_signal(&sync->job_ready);
	pthread_mutex_unlock(&sync->lock);
}

// ---------------------------------------------------------------------------
// public face
// ---------------------------------------------------------------------------

void streamsync_favorites_refresh(streamsync_t *sync, void (*done)(void)) {
	if (!sync->ops->logged_in()) {
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_FAVORITES_LOAD, .changed = done};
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
	submit(sync, &job);
}

void streamsync_playlist_add(streamsync_t *sync, const char *playlist_id, long track_id, streamsync_done_cb done,
			     void *user) {
	if (!sync->ops->numeric_playlist_ids &&
		(!playlist_id || !playlist_id[0] || strlen(playlist_id) >= (size_t)sync->ops->id_max)) {
		if (done) {
			done(false, tr(sync->ops->msg_playlist_without_id), user);
		}
		return;
	}
	streamsync_job_t job = {.kind = STREAMSYNC_JOB_PLAYLIST_ADD, .track_id = track_id, .done = done, .user = user};
	snprintf(job.playlist_id, (size_t)sync->ops->id_max, "%s", playlist_id ? playlist_id : "");
	submit(sync, &job);
}

void streamsync_playlist_remove_track(streamsync_t *sync, const char *playlist_id, long track_id, const char *entry_id,
									 streamsync_done_cb done, void *user) {
	streamsync_job_t job = {
		.kind = STREAMSYNC_JOB_PLAYLIST_REMOVE_TRACK, .track_id = track_id, .done = done, .user = user};
	if (!playlist_id || !playlist_id[0] || strlen(playlist_id) >= (size_t)sync->ops->id_max ||
		!entry_id || !entry_id[0] || strlen(entry_id) >= sizeof(job.entry_id) || track_id <= 0) {
		if (done) {
			done(false, tr(sync->ops->msg_track_without_id), user);
		}
		return;
	}
	strcpy(job.playlist_id, playlist_id);
	strcpy(job.entry_id, entry_id);
	submit(sync, &job);
}

void streamsync_playlist_create_with(streamsync_t *sync, const char *name, long track_id, streamsync_done_cb done,
				     void *user) {
	streamsync_job_t job = {
		.kind = STREAMSYNC_JOB_PLAYLIST_CREATE, .track_id = track_id, .done = done, .user = user};
	if (name && strlen(name) >= sizeof(job.name)) {
		if (done) {
			done(false, tr("playlist_cannot_create_the_playlist"), user);
		}
		return;
	}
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

void streamsync_playlist_remove(streamsync_t *sync, const char *playlist_id, streamsync_done_cb done, void *user) {
	if (!sync->ops->numeric_playlist_ids &&
		(!playlist_id || !playlist_id[0] || strlen(playlist_id) >= (size_t)sync->ops->id_max)) {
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
