#ifndef STREAMCACHE_DASH_H
#define STREAMCACHE_DASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "src/system/library/mp4flac.h"

// The DASH shape shared by Tidal and YouTube Music: an init segment followed by
// numbered segments, unwrapped from fragmented MP4 into FLAC as they arrive.
// The segment URL building and the download bookkeeping stay with the provider;
// fetching, unwrapping and the prebuffer head are here.

#define STREAMCACHE_DASH_SEGMENT_LIMIT (8 * 1024 * 1024)
#define STREAMCACHE_DASH_TIMEOUT_SECS 20
#define STREAMCACHE_DASH_HEAD_SEGMENTS 3

typedef struct {
	const char *label;

	// Translation keys, applied by the provider's callbacks.
	const char *cannot_reach_key;
	const char *format_key;

	const char *init_url;
	const char *codecs;
	int start_number;
	int segment_count;
	unsigned generation;

	unsigned (*current_generation)(void);
	const void *stream;
	bool (*segment_url)(const void *stream, int index, char *out, size_t size);
	bool (*open_output)(void *opaque);

	mp4flac_t *unwrap;
	FILE **f;
	long *done;
	int *next_segment;
	const char *path;

	void (*set_error_raw)(const char *text);
	void (*set_error_key)(const char *key);
	void (*prune)(long bytes);
	void (*slow_start)(int seconds);

	void *opaque;
	char *out;
	size_t out_size;
} streamcache_dash_t;

typedef enum {
	STREAMCACHE_DASH_OPEN_FAILED = 0, // before output: caller frees, turn still held
	STREAMCACHE_DASH_PUMP_FAILED,     // output open: caller must end the download
	STREAMCACHE_DASH_COMPLETE,        // whole track arrived: caller must end it
	STREAMCACHE_DASH_RUNNING,         // output open, the rest belongs to a thread
} streamcache_dash_result_t;

bool streamcache_dash_pump(const streamcache_dash_t *d, int count, bool *finished);
streamcache_dash_result_t streamcache_dash_start(streamcache_dash_t *d);

#endif /* STREAMCACHE_DASH_H */
