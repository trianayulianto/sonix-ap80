// Host test for the shared queue-watchdog decision (streampage_queue.c).
//
// The production tick is called with a fake playlist and cache: no LVGL, no
// real queue, no network. Each scenario asserts the calls the page's adapters
// would receive: protected paths, the requested track id and the network flag.

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/streaming/streampage_queue.h"

#define MAX_ROWS 80

typedef struct {
	bool library;
	bool transfer;
	bool have_tracks;
	int count;
	int current;

	const char *path[MAX_ROWS];
	long id[MAX_ROWS];
	bool cached[MAX_ROWS];

	bool waiting;

	int protected_calls;
	int protected_count;
	char protected_paths[STREAMPAGE_QUEUE_MAX_PROTECTED][STREAMPAGE_QUEUE_PATH_MAX];

	int want_calls;
	long want_id;
	int network_calls;
	bool network_wanted;
	int path_calls;
	int current_calls;
} fake_t;

static int row_of(fake_t *f, const char *path) {
	for (int i = 0; i < f->count; i++) {
		if (f->path[i] && strcmp(f->path[i], path) == 0) {
			return i;
		}
	}
	return -1;
}

static bool fake_library_backed(void *user) { return ((fake_t *)user)->library; }
static int fake_count(void *user) { return ((fake_t *)user)->count; }

static int fake_current(void *user) {
	fake_t *f = user;
	f->current_calls++;
	return f->current;
}

static bool fake_path_at(void *user, int index, char *out, size_t size) {
	fake_t *f = user;
	f->path_calls++;
	if (index < 0 || index >= f->count || !f->path[index]) {
		return false;
	}
	snprintf(out, size, "%s", f->path[index]);
	return true;
}

static bool fake_transfer_on(void *user) { return ((fake_t *)user)->transfer; }
static bool fake_have_tracks(void *user) { return ((fake_t *)user)->have_tracks; }

static void fake_set_protected(void *user, const char *const *paths, int count) {
	fake_t *f = user;
	f->protected_calls++;
	f->protected_count = count;
	for (int i = 0; i < count && i < STREAMPAGE_QUEUE_MAX_PROTECTED; i++) {
		snprintf(f->protected_paths[i], sizeof(f->protected_paths[i]), "%s", paths[i] ? paths[i] : "");
	}
}

static bool fake_owns(void *user, const char *path) {
	(void)user;
	return strncmp(path, "/qobuz/", 7) == 0;
}

static long fake_track_id(void *user, const char *path) {
	fake_t *f = user;
	int row = row_of(f, path);
	return row >= 0 ? f->id[row] : 0;
}

static bool fake_cached(void *user, long id) {
	fake_t *f = user;
	for (int i = 0; i < f->count; i++) {
		if (f->id[i] == id) {
			return f->cached[i];
		}
	}
	return false;
}

static bool fake_waiting(void *user) { return ((fake_t *)user)->waiting; }
static void fake_set_waiting(void *user, bool waiting) { ((fake_t *)user)->waiting = waiting; }

static void fake_set_want_id(void *user, long id) {
	fake_t *f = user;
	f->want_calls++;
	f->want_id = id;
}

static void fake_set_network_wanted(void *user, bool wanted) {
	fake_t *f = user;
	f->network_calls++;
	f->network_wanted = wanted;
}

static const streampage_queue_ops_t OPS = {
	.library_backed = fake_library_backed,
	.count = fake_count,
	.current = fake_current,
	.path_at = fake_path_at,
	.transfer_on = fake_transfer_on,
	.have_tracks = fake_have_tracks,
	.set_protected = fake_set_protected,
	.owns = fake_owns,
	.track_id = fake_track_id,
	.cached = fake_cached,
	.waiting = fake_waiting,
	.set_waiting = fake_set_waiting,
	.set_want_id = fake_set_want_id,
	.set_network_wanted = fake_set_network_wanted,
};

static void fake_reset(fake_t *f) {
	memset(f, 0, sizeof(*f));
	f->have_tracks = true;
}

static void add_row(fake_t *f, int row, const char *path, long id, bool cached) {
	f->path[row] = path;
	f->id[row] = id;
	f->cached[row] = cached;
}

static int failures;

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                             \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                        \
			failures++;                                                                                            \
		}                                                                                                          \
	} while (0)

// A shuffled mixed queue: current is a Qobuz track, one Tidal and one local
// path sit inside the window, and only the later Qobuz track is missing.
static void test_shuffled_mixed(void) {
	fake_t f;
	fake_reset(&f);
	f.count = 5;
	f.current = 1;
	add_row(&f, 0, "/local/zero.flac", 0, false);
	add_row(&f, 1, "/qobuz/11.flac", 11, true);
	add_row(&f, 2, "/tidal/99.flac", 99, false);
	add_row(&f, 3, "/qobuz/13.flac", 13, false);
	add_row(&f, 4, "/local/four.flac", 0, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.protected_calls == 1);
	CHECK(f.protected_count == 4);
	CHECK(strcmp(f.protected_paths[0], "/qobuz/11.flac") == 0);
	CHECK(strcmp(f.protected_paths[1], "/tidal/99.flac") == 0);
	CHECK(strcmp(f.protected_paths[2], "/qobuz/13.flac") == 0);
	CHECK(strcmp(f.protected_paths[3], "/local/four.flac") == 0);
	CHECK(f.want_calls == 1);
	CHECK(f.want_id == 13);
	CHECK(f.network_calls == 1);
	CHECK(f.network_wanted);
}

// A missing fourth slot is outside current..current+2: nothing is requested.
static void test_window_miss(void) {
	fake_t f;
	fake_reset(&f);
	f.count = 5;
	f.current = 0;
	add_row(&f, 0, "/local/zero.flac", 0, false);
	add_row(&f, 1, "/qobuz/21.flac", 21, true);
	add_row(&f, 2, "/local/two.flac", 0, false);
	add_row(&f, 3, "/qobuz/22.flac", 22, false);
	add_row(&f, 4, "/qobuz/23.flac", 23, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.protected_count == 5);
	CHECK(f.want_id == 0);
	CHECK(!f.network_wanted);
}

// A library queue reads no paths and clears protection; the wait is dropped.
static void test_library(void) {
	fake_t f;
	fake_reset(&f);
	f.library = true;
	f.waiting = true;
	f.count = 3;
	f.current = 1;
	add_row(&f, 0, "/qobuz/31.flac", 31, false);
	add_row(&f, 1, "/qobuz/32.flac", 32, false);
	add_row(&f, 2, "/qobuz/33.flac", 33, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.path_calls == 0);
	CHECK(f.protected_calls == 1);
	CHECK(f.protected_count == 0);
	CHECK(f.want_id == 0);
	CHECK(!f.waiting);
	CHECK(!f.network_wanted);
}

// Wi-Fi transfer: the queue is still protected, but no download is requested
// and the wait is dropped.
static void test_transfer(void) {
	fake_t f;
	fake_reset(&f);
	f.transfer = true;
	f.waiting = true;
	f.count = 3;
	f.current = 0;
	add_row(&f, 0, "/qobuz/41.flac", 41, false);
	add_row(&f, 1, "/qobuz/42.flac", 42, false);
	add_row(&f, 2, "/local/two.flac", 0, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.protected_count == 3);
	CHECK(f.want_id == 0);
	CHECK(!f.waiting);
	CHECK(!f.network_wanted);
	CHECK(f.path_calls >= 3);
}

// A wait left raised for a slot that is now another service's file is cleared
// by the final re-read of the current position.
static void test_stale_wait(void) {
	fake_t f;
	fake_reset(&f);
	f.waiting = true;
	f.count = 3;
	f.current = 1;
	add_row(&f, 0, "/qobuz/51.flac", 51, true);
	add_row(&f, 1, "/local/one.flac", 0, false);
	add_row(&f, 2, "/qobuz/52.flac", 52, true);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(!f.waiting);
	CHECK(f.want_id == 0);
	CHECK(!f.network_wanted);
}

// A live wait on an owned, missing track keeps the radio awake even when no
// new want id is computed.
static void test_live_wait(void) {
	fake_t f;
	fake_reset(&f);
	f.waiting = true;
	f.count = 1;
	f.current = 0;
	add_row(&f, 0, "/qobuz/61.flac", 61, true);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.waiting);
	CHECK(f.want_id == 0);
	CHECK(f.network_wanted);
}

// Empty provider track list: no lookup, even though paths may already be set.
static void test_no_tracks(void) {
	fake_t f;
	fake_reset(&f);
	f.have_tracks = false;
	f.count = 2;
	f.current = 0;
	add_row(&f, 0, "/qobuz/71.flac", 71, false);
	add_row(&f, 1, "/qobuz/72.flac", 72, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.protected_count == 2);
	CHECK(f.want_id == 0);
}

// Two pages tick independently: neither context's scratch buffers or recorded
// demands leak into the other.
static void test_independent_instances(void) {
	fake_t a, b;
	fake_reset(&a);
	fake_reset(&b);
	a.count = 3;
	a.current = 0;
	add_row(&a, 0, "/qobuz/a1.flac", 101, false);
	add_row(&a, 1, "/qobuz/a2.flac", 102, false);
	add_row(&a, 2, "/qobuz/a3.flac", 103, false);
	b.count = 3;
	b.current = 2;
	add_row(&b, 0, "/qobuz/b0.flac", 200, false);
	add_row(&b, 1, "/qobuz/b1.flac", 201, false);
	add_row(&b, 2, "/qobuz/b2.flac", 202, false);

	streampage_queue_ops_t ops_a = OPS;
	ops_a.user = &a;
	streampage_queue_t qa;
	streampage_queue_init(&qa, &ops_a);
	streampage_queue_tick(&qa);

	streampage_queue_ops_t ops_b = OPS;
	ops_b.user = &b;
	streampage_queue_t qb;
	streampage_queue_init(&qb, &ops_b);
	streampage_queue_tick(&qb);

	CHECK(a.want_id == 101);
	CHECK(a.protected_count == 3);
	CHECK(strcmp(a.protected_paths[0], "/qobuz/a1.flac") == 0);
	CHECK(b.want_id == 202);
	CHECK(b.protected_count == 1);
	CHECK(strcmp(b.protected_paths[0], "/qobuz/b2.flac") == 0);
	// The first context still holds the paths it was built with.
	CHECK(strcmp(qa.paths[0], "/qobuz/a1.flac") == 0);
	CHECK(strcmp(qb.paths[0], "/qobuz/b2.flac") == 0);
}

// Current index -1: nothing protected or requested.
static void test_no_current(void) {
	fake_t f;
	fake_reset(&f);
	f.count = 2;
	f.current = -1;
	add_row(&f, 0, "/qobuz/81.flac", 81, false);
	add_row(&f, 1, "/qobuz/82.flac", 82, false);


	streampage_queue_ops_t ops = OPS;
	ops.user = &f;
	streampage_queue_t q;
	streampage_queue_init(&q, &ops);
	streampage_queue_tick(&q);

	CHECK(f.protected_count == 0);
	CHECK(f.want_id == 0);
	CHECK(!f.network_wanted);
}

int main(void) {
	test_shuffled_mixed();
	test_window_miss();
	test_library();
	test_transfer();
	test_stale_wait();
	test_live_wait();
	test_no_tracks();
	test_independent_instances();
	test_no_current();

	if (failures) {
		fprintf(stderr, "test_streampage_queue: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_streampage_queue: ok\n");
	return 0;
}
