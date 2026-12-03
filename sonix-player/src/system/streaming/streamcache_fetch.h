#ifndef STREAMCACHE_FETCH_H
#define STREAMCACHE_FETCH_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "src/system/net/http.h"

// The shared plumbing of a streaming cache download: the turn, the generation
// counter that cancels a download when the track changes, the one active
// stream that can be woken, the network-wanted flag and the slow-start
// callback. The pumping itself stays with each provider -- a DASH manifest and
// a ranged URL are different things.
//
// One instance per provider; the turn itself is device-wide and lives in
// streamturn.c.

typedef struct {
	const char *label;
	const char *thread_name;

	pthread_mutex_t gen_lock;
	unsigned generation;

	pthread_mutex_t active_lock;
	http_stream_t *active_stream;
	long long active_id;
	char active_path[512];

	volatile bool network_wanted;
	void (*slow_start_cb)(int seconds);
} streamcache_fetch_t;

#define STREAMCACHE_FETCH_INIT(label_, thread_)                                                                        \
	{                                                                                                              \
		.label = (label_), .thread_name = (thread_),                                                           \
		.gen_lock = PTHREAD_MUTEX_INITIALIZER, .active_lock = PTHREAD_MUTEX_INITIALIZER, .generation = 1        \
	}

unsigned streamcache_fetch_generation(streamcache_fetch_t *fetch);
void streamcache_fetch_abandon_all(streamcache_fetch_t *fetch);

void streamcache_fetch_publish_id(streamcache_fetch_t *fetch, long long id);
void streamcache_fetch_publish_stream(streamcache_fetch_t *fetch, http_stream_t *stream, long long id);
void streamcache_fetch_publish_path(streamcache_fetch_t *fetch, const char *path);
void streamcache_fetch_clear_active(streamcache_fetch_t *fetch, long long id);
// Takes the stream out of view and clears the id in one lock, the order
// download_end needs before it closes and frees anything.
void streamcache_fetch_release(streamcache_fetch_t *fetch, const http_stream_t *stream, long long id);

long long streamcache_fetch_active_id(streamcache_fetch_t *fetch);
bool streamcache_fetch_active_path(streamcache_fetch_t *fetch, char *out, size_t size);

void streamcache_fetch_set_network_wanted(streamcache_fetch_t *fetch, bool wanted);
bool streamcache_fetch_network_wanted(streamcache_fetch_t *fetch);
void streamcache_fetch_set_slow_start_cb(streamcache_fetch_t *fetch, void (*cb)(int seconds));
void streamcache_fetch_slow_start(streamcache_fetch_t *fetch, int seconds);

void streamcache_fetch_wait_idle(void);
void streamcache_fetch_acquire(void);
void streamcache_fetch_release_turn(void);

// Opens the marker and the output file in the order that keeps a power cut safe
// (an orphan marker beats an incomplete-looking file). Returns 0, or the errno
// of the failed fopen for the caller to translate.
int streamcache_fetch_open_output(FILE **f, const char *path, const char *marker, const char *label);

#endif /* STREAMCACHE_FETCH_H */
