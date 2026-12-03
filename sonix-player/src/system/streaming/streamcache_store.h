#ifndef STREAMCACHE_STORE_H
#define STREAMCACHE_STORE_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

// The on-card half of a streaming cache, shared by Qobuz, Tidal, YouTube Music
// and podcasts: the directory, the growing-file markers, measuring and pruning,
// the periodic sweep, the protected/recent rings, the cover cleanup and the
// .tags sidecar reader.
//
// Each provider owns one instance; they are different directories and must not
// share a recent ring or a protected set.

#define STREAMCACHE_PATH_MAX 512
#define STREAMCACHE_PROTECTED_MAX 64
#define STREAMCACHE_RECENT_MAX 8

typedef struct {
	char name[64];
	long long size;
	long long atime; // last access: what tells which tracks are listened to
} streamcache_entry_t;

typedef struct {
	const char *label;    // log prefix, e.g. "qobuzcache"
	const char *art_name; // sibling art directory, e.g. "qobuz-art"
	long long max_bytes;
	int clear_every;

	char dir[STREAMCACHE_PATH_MAX];

	pthread_mutex_t protected_lock;
	char protected_paths[STREAMCACHE_PROTECTED_MAX][STREAMCACHE_PATH_MAX];
	int protected_count;

	pthread_mutex_t recent_lock;
	char recent_paths[STREAMCACHE_RECENT_MAX][STREAMCACHE_PATH_MAX];
	int recent_next;

	int played_since_clear;
} streamcache_store_t;

#define STREAMCACHE_STORE_INIT(label_, art_, max_, every_)                                                             \
	{                                                                                                              \
		.label = (label_), .art_name = (art_), .max_bytes = (max_), .clear_every = (every_),                    \
		.protected_lock = PTHREAD_MUTEX_INITIALIZER, .recent_lock = PTHREAD_MUTEX_INITIALIZER                   \
	}

void streamcache_store_set_root(streamcache_store_t *store, const char *sd_root, const char *subdir);
bool streamcache_store_ready(const streamcache_store_t *store);
const char *streamcache_store_dir(const streamcache_store_t *store);
bool streamcache_store_owns(const streamcache_store_t *store, const char *path);

bool streamcache_store_ensure_dir(streamcache_store_t *store);
// Writes "<dir>/<id>.<ext>"; id_text is the provider's id already formatted.
void streamcache_store_path(const streamcache_store_t *store, const char *id_text, const char *ext, char *out,
			    size_t size);
void streamcache_store_marker_path(const char *path, char *out, size_t size);
bool streamcache_store_have_file(const char *path, char *out, size_t size);

long long streamcache_store_bytes(streamcache_store_t *store);
void streamcache_store_prune(streamcache_store_t *store, long long keep_room_for);

void streamcache_store_set_protected(streamcache_store_t *store, const char *const *paths, int count);
void streamcache_store_clear(streamcache_store_t *store, bool keep_playing);
void streamcache_store_clear_on_exit(streamcache_store_t *store);
void streamcache_store_note_played(streamcache_store_t *store, const char *path);

bool streamcache_store_read_tag(const char *path, const char *key, char *out, size_t size);

#endif /* STREAMCACHE_STORE_H */
