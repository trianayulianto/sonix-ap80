#include "streamcache_fetch.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "src/system/streaming/streamturn.h"

unsigned streamcache_fetch_generation(streamcache_fetch_t *fetch) {
	pthread_mutex_lock(&fetch->gen_lock);
	unsigned value = fetch->generation;
	pthread_mutex_unlock(&fetch->gen_lock);
	return value;
}

void streamcache_fetch_abandon_all(streamcache_fetch_t *fetch) {
	pthread_mutex_lock(&fetch->gen_lock);
	fetch->generation++;
	pthread_mutex_unlock(&fetch->gen_lock);

	// On a real network the counter bump alone is not enough: the downloader
	// only notices at the next chunk, and if the socket is idle (Wi-Fi
	// breathing, a slow server) the next chunk arrives after the receive
	// timeout, twenty seconds. For all that time the abandoned download holds
	// the turn and the track the user just asked for cannot start.
	//
	// The wake is the same one the radio uses: shut the socket down under the
	// blocked recv(), which returns at once, and the download loop sees the
	// changed counter and releases the turn immediately.
	pthread_mutex_lock(&fetch->active_lock);
	if (fetch->active_stream) {
		http_stream_wake(fetch->active_stream);
	}
	pthread_mutex_unlock(&fetch->active_lock);
}

void streamcache_fetch_publish_id(streamcache_fetch_t *fetch, long long id) {
	pthread_mutex_lock(&fetch->active_lock);
	fetch->active_id = id;
	pthread_mutex_unlock(&fetch->active_lock);
}

void streamcache_fetch_publish_stream(streamcache_fetch_t *fetch, http_stream_t *stream, long long id) {
	pthread_mutex_lock(&fetch->active_lock);
	fetch->active_stream = stream;
	fetch->active_id = id;
	pthread_mutex_unlock(&fetch->active_lock);
}

void streamcache_fetch_publish_path(streamcache_fetch_t *fetch, const char *path) {
	pthread_mutex_lock(&fetch->active_lock);
	snprintf(fetch->active_path, sizeof(fetch->active_path), "%s", path ? path : "");
	pthread_mutex_unlock(&fetch->active_lock);
}

void streamcache_fetch_clear_active(streamcache_fetch_t *fetch, long long id) {
	pthread_mutex_lock(&fetch->active_lock);
	if (fetch->active_id == id) {
		fetch->active_id = 0;
		fetch->active_path[0] = '\0';
	}
	pthread_mutex_unlock(&fetch->active_lock);
}

void streamcache_fetch_release(streamcache_fetch_t *fetch, const http_stream_t *stream, long long id) {
	pthread_mutex_lock(&fetch->active_lock);
	if (fetch->active_stream == stream) {
		fetch->active_stream = NULL;
	}
	if (fetch->active_id == id) {
		fetch->active_id = 0;
		fetch->active_path[0] = '\0';
	}
	pthread_mutex_unlock(&fetch->active_lock);
}

long long streamcache_fetch_active_id(streamcache_fetch_t *fetch) {
	pthread_mutex_lock(&fetch->active_lock);
	long long id = fetch->active_id;
	pthread_mutex_unlock(&fetch->active_lock);
	return id;
}

bool streamcache_fetch_active_path(streamcache_fetch_t *fetch, char *out, size_t size) {
	pthread_mutex_lock(&fetch->active_lock);
	bool present = fetch->active_path[0] != '\0';
	if (present && out && size) {
		snprintf(out, size, "%s", fetch->active_path);
	}
	pthread_mutex_unlock(&fetch->active_lock);
	return present;
}

void streamcache_fetch_set_network_wanted(streamcache_fetch_t *fetch, bool wanted) {
	fetch->network_wanted = wanted;
}

bool streamcache_fetch_network_wanted(streamcache_fetch_t *fetch) { return fetch->network_wanted; }

void streamcache_fetch_set_slow_start_cb(streamcache_fetch_t *fetch, void (*cb)(int seconds)) {
	fetch->slow_start_cb = cb;
}

void streamcache_fetch_slow_start(streamcache_fetch_t *fetch, int seconds) {
	if (fetch->slow_start_cb) {
		fetch->slow_start_cb(seconds);
	}
}

int streamcache_fetch_open_output(FILE **f, const char *path, const char *marker, const char *label) {
	// The marker before the file: if power is lost between the two lines, an
	// orphan marker (which does nothing) is better than an incomplete file that
	// looks good.
	FILE *m = fopen(marker, "wb");
	if (m) {
		fclose(m);
	}

	*f = fopen(path, "wb");
	if (!*f) {
		int err = errno;
		fprintf(stderr, "%s: %s does not open for writing: %s\n", label, path, strerror(err));
		return err;
	}
	return 0;
}

void streamcache_fetch_wait_idle(void) { streamturn_wait_idle(); }

void streamcache_fetch_acquire(void) { streamturn_acquire(); }

void streamcache_fetch_release_turn(void) { streamturn_release(); }
