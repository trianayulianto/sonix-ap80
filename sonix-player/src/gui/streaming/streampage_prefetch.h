#ifndef STREAMPAGE_PREFETCH_H
#define STREAMPAGE_PREFETCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>

// Background prefetch scheduling for the Qobuz, Tidal and YouTube Music pages.
//
// One instance per page: its own mutex, condition variable and detached worker.
// The shared part is the state machine -- lazy start, wake, the 4-second
// same-id retry, the idle wait and the completion bookkeeping. The provider
// keeps the typed lookup, the URL/manifest resolution and the actual download
// (see the ops below), plus its cache and its resume callback.
//
// Two cancellation boundaries are deliberately different:
//   * after the download slot frees up, ANY change of the wanted id, zero
//     included, suppresses the work (the request was withdrawn);
//   * after the URL was resolved, only a different NONZERO id suppresses the
//     cache start (zero means "nothing queued", not "do not finish this").

#define STREAMPAGE_PREFETCH_RETRY_MS 4000

typedef enum {
	STREAMPAGE_PREFETCH_OK = 0,
	STREAMPAGE_PREFETCH_FAILED,	 // resolved but did not download
	STREAMPAGE_PREFETCH_NOT_FOUND, // not in the provider's typed list
} streampage_prefetch_result_t;

typedef struct streampage_prefetch streampage_prefetch_t;

typedef struct {
	// Copies the provider's typed row for `id` into its staging slot before
	// wait_idle runs. False when the id is not in the list it knows.
	bool (*take)(void *user, long id);
	// Waits until the provider's single download slot is free.
	void (*wait_idle)(void *user);
	// Resolves the staged row and downloads it.
	streampage_prefetch_result_t (*prepare)(void *user, long id);
	// True when the cache is downloading exactly `id` right now.
	bool (*downloading)(void *user, long id);
	// Cancels only this provider's downloads.
	void (*abandon)(void *user);
	// The provider's resume-if-waiting callback, already posted to the GUI.
	void (*post_resume)(void *user);
	void (*log_not_found)(void *user, long id);
	void (*log_failed)(void *user, long id);
	void (*log_stale)(void *user, long id);
	// Runs once at the top of the detached worker (the provider names it).
	void (*begin)(void *user);
	uint32_t (*tick)(void *user);
	// The provider's short pause before re-reading a just-failed id.
	void (*retry_pause)(void *user);
	void *user;
} streampage_prefetch_ops_t;

struct streampage_prefetch {
	const streampage_prefetch_ops_t *ops;
	pthread_mutex_t lock;
	pthread_cond_t ready;
	long want_id; // 0 = nothing to do
	bool started;
	long failed_id;
	uint32_t failed_ms;
};

void streampage_prefetch_init(streampage_prefetch_t *p, const streampage_prefetch_ops_t *ops);
// Lazily starts the detached worker and wakes it.
void streampage_prefetch_submit(streampage_prefetch_t *p);
// Sets the wanted id (0 clears it) and wakes the worker if it changed.
void streampage_prefetch_want(streampage_prefetch_t *p, long id);
// Wakes the worker regardless of whether the id changed (an urgent switch).
void streampage_prefetch_wake(streampage_prefetch_t *p);
// True when a nonzero wanted id differs from `id`: the URL-resolution border.
bool streampage_prefetch_superseded(streampage_prefetch_t *p, long id);
// One worker decision. Returns false when there is nothing wanted. The real
// worker waits on the condition first; tests call this directly.
bool streampage_prefetch_serve(streampage_prefetch_t *p);

#endif /* STREAMPAGE_PREFETCH_H */
