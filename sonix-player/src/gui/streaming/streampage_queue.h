#ifndef STREAMPAGE_QUEUE_H
#define STREAMPAGE_QUEUE_H

#include <stdbool.h>
#include <stddef.h>

// The once-a-second queue watchdog shared by the Qobuz, Tidal and YouTube
// Music pages.
//
// It answers two questions that need the playback queue, which belongs to the
// GUI thread: which queued cache files must not be evicted, and which track
// the prefetch thread should download next. The pages differ only in the
// playlist and cache they ask; this module keeps the decision, the provider
// supplies the answers through the ops table and owns its one instance.

#define STREAMPAGE_QUEUE_MAX_PROTECTED 64
#define STREAMPAGE_QUEUE_PATH_MAX 512
// The window searched for a missing track: current through current+2.
#define STREAMPAGE_QUEUE_AHEAD 2

typedef struct {
	bool (*library_backed)(void *user);
	int (*count)(void *user);
	int (*current)(void *user);
	bool (*path_at)(void *user, int index, char *out, size_t size);
	bool (*transfer_on)(void *user);
	// The provider has at least one of its own typed tracks to look up.
	bool (*have_tracks)(void *user);

	void (*set_protected)(void *user, const char *const *paths, int count);
	bool (*owns)(void *user, const char *path);
	long (*track_id)(void *user, const char *path);
	bool (*cached)(void *user, long id);

	bool (*waiting)(void *user);
	void (*set_waiting)(void *user, bool waiting);
	void (*set_want_id)(void *user, long id);
	void (*set_network_wanted)(void *user, bool wanted);

	void *user;
} streampage_queue_ops_t;

typedef struct {
	const streampage_queue_ops_t *ops;
	// The paths handed to set_protected. One buffer per page, not per tick.
	char paths[STREAMPAGE_QUEUE_MAX_PROTECTED][STREAMPAGE_QUEUE_PATH_MAX];
} streampage_queue_t;

void streampage_queue_init(streampage_queue_t *q, const streampage_queue_ops_t *ops);
void streampage_queue_tick(streampage_queue_t *q);

#endif /* STREAMPAGE_QUEUE_H */
