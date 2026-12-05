// Host test for the shared prefetch scheduler (streampage_prefetch.c).
//
// The production scheduler is driven synchronously with a fake tick, fake cache
// and controlled callbacks: no worker thread, no four-second sleep, no network.
// It asserts the decisions at both cancellation borders and the ordered calls
// the provider adapters would receive.

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/streaming/streampage_prefetch.h"

typedef struct {
	streampage_prefetch_t *p;
	streampage_prefetch_ops_t ops;

	bool take_ok;
	bool prepare_ok;
	bool downloading;

	// Change the wanted id from inside a callback, as another thread would
	// while the worker is between steps.
	bool take_change;
	long take_want;
	bool idle_change;
	long idle_want;
	bool prepare_change;
	long prepare_want;

	uint32_t now;
	int take_calls;
	int idle_calls;
	int prepare_calls;
	int abandon_calls;
	int resume_calls;
	int pause_calls;
	int not_found_logs;
	int failed_logs;
	int stale_logs;
	long prepared_id;
	char order[32];
	int order_len;
} fake_t;

static void note(fake_t *f, char step) {
	if (f->order_len < (int)sizeof(f->order) - 1) {
		f->order[f->order_len++] = step;
		f->order[f->order_len] = '\0';
	}
}

static void set_want(fake_t *f, long id) { streampage_prefetch_want(f->p, id); }

static bool fake_take(void *user, long id) {
	fake_t *f = user;
	f->take_calls++;
	note(f, 'T');
	if (f->take_change) {
		set_want(f, f->take_want);
	}
	return f->take_ok || id == 0;
}

static void fake_wait_idle(void *user) {
	fake_t *f = user;
	f->idle_calls++;
	note(f, 'I');
	if (f->idle_change) {
		set_want(f, f->idle_want);
	}
}

static streampage_prefetch_result_t fake_prepare(void *user, long id) {
	fake_t *f = user;
	f->prepare_calls++;
	f->prepared_id = id;
	note(f, 'P');
	if (f->prepare_change) {
		set_want(f, f->prepare_want);
	}
	return f->prepare_ok ? STREAMPAGE_PREFETCH_OK : STREAMPAGE_PREFETCH_FAILED;
}

static bool fake_downloading(void *user, long id) {
	(void)id;
	return ((fake_t *)user)->downloading;
}

static void fake_abandon(void *user) {
	fake_t *f = user;
	f->abandon_calls++;
	note(f, 'A');
}

static void fake_post_resume(void *user) {
	fake_t *f = user;
	f->resume_calls++;
	note(f, 'R');
}

static void fake_log_not_found(void *user, long id) {
	(void)id;
	((fake_t *)user)->not_found_logs++;
}

static void fake_log_failed(void *user, long id) {
	(void)id;
	((fake_t *)user)->failed_logs++;
}

static void fake_log_stale(void *user, long id) {
	(void)id;
	((fake_t *)user)->stale_logs++;
}

static void fake_begin(void *user) { (void)user; }
static uint32_t fake_tick(void *user) { return ((fake_t *)user)->now; }
static void fake_pause(void *user) { ((fake_t *)user)->pause_calls++; }

static const streampage_prefetch_ops_t OPS = {
	.take = fake_take,
	.wait_idle = fake_wait_idle,
	.prepare = fake_prepare,
	.downloading = fake_downloading,
	.abandon = fake_abandon,
	.post_resume = fake_post_resume,
	.log_not_found = fake_log_not_found,
	.log_failed = fake_log_failed,
	.log_stale = fake_log_stale,
	.begin = fake_begin,
	.tick = fake_tick,
	.retry_pause = fake_pause,
};

static int failures;

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                             \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                        \
			failures++;                                                                                            \
		}                                                                                                          \
	} while (0)

static void setup(fake_t *f, streampage_prefetch_t *p, long id) {
	memset(f, 0, sizeof(*f));
	f->p = p;
	f->take_ok = true;
	f->prepare_ok = true;
	// Each fake owns its ops table so its user pointer cannot leak between tests.
	f->ops = OPS;
	f->ops.user = f;
	streampage_prefetch_init(p, &f->ops);
	set_want(f, id);
}

// A change to zero while the slot is busy suppresses the work.
static void test_idle_cancel_zero(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.idle_change = true;
	f.idle_want = 0;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.take_calls == 1);
	CHECK(f.idle_calls == 1);
	CHECK(f.prepare_calls == 0);
	CHECK(f.resume_calls == 0);
	CHECK(strcmp(f.order, "TI") == 0);
}

// A change to zero during the typed lookup also suppresses the work.
static void test_lookup_cancel_zero(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.take_change = true;
	f.take_want = 0;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.take_calls == 1);
	CHECK(f.idle_calls == 1);
	CHECK(f.prepare_calls == 0);
	CHECK(f.resume_calls == 0);
}

// A switched request during URL resolution: only the provider's own download is
// dropped, no global abandon, and B stays pending.
static void test_start_switch_to_b(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.prepare_change = true;
	f.prepare_want = 9;
	f.downloading = true;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepare_calls == 1);
	CHECK(f.prepared_id == 7);
	CHECK(f.abandon_calls == 1);
	CHECK(f.stale_logs == 1);
	CHECK(f.resume_calls == 0);
	CHECK(f.p->want_id == 9);
	CHECK(strcmp(f.order, "TIPA") == 0);

	// B is still pending and runs on the next decision.
	f.prepare_change = false;
	f.downloading = false;
	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepared_id == 9);
	CHECK(f.resume_calls == 1);
	CHECK(f.p->want_id == 0);
}

// Same id retried only after the retry window; a different id is not blocked.
static void test_failure_retry(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.prepare_ok = false;
	f.now = 1000;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepare_calls == 1);
	CHECK(f.failed_logs == 1);
	CHECK(f.p->want_id == 0);

	set_want(&f, 7);
	f.now = 1000;
	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepare_calls == 1);
	CHECK(f.pause_calls == 1);

	f.now = 1000 + STREAMPAGE_PREFETCH_RETRY_MS;
	f.prepare_ok = true;
	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepare_calls == 2);
	CHECK(f.p->want_id == 0);

	// A different id is never blocked by A's failure window.
	f.prepare_ok = false;
	set_want(&f, 7);
	CHECK(streampage_prefetch_serve(&p));
	set_want(&f, 8);
	f.now = 1000;
	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.prepared_id == 8);
}

// An id that is no longer in the typed list is dropped and does not resume.
static void test_not_found(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.take_ok = false;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.not_found_logs == 1);
	CHECK(f.idle_calls == 0);
	CHECK(f.prepare_calls == 0);
	CHECK(f.resume_calls == 0);
	CHECK(f.p->want_id == 0);
}

// The wanted id staying the same through the download is not "superseded": the
// matching active download is left alone and the resume is posted once.
static void test_matching_active_id(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.prepare_change = true;
	f.prepare_want = 7;
	f.downloading = true;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.abandon_calls == 0);
	CHECK(f.resume_calls == 1);
	CHECK(f.p->want_id == 0);

	CHECK(!streampage_prefetch_serve(&p));
	CHECK(f.resume_calls == 1);
}

// A stale completion whose download is no longer active does not abandon
// anything; the new request remains pending.
static void test_stale_not_downloading(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 7);
	f.prepare_change = true;
	f.prepare_want = 9;
	f.downloading = false;

	CHECK(streampage_prefetch_serve(&p));
	CHECK(f.abandon_calls == 0);
	CHECK(f.resume_calls == 0);
	CHECK(f.p->want_id == 9);
}

// No wanted id: the worker would block on its condition and the decision does
// nothing.
static void test_idle_no_work(void) {
	fake_t f;
	streampage_prefetch_t p;
	setup(&f, &p, 0);

	CHECK(!streampage_prefetch_serve(&p));
	CHECK(f.take_calls == 0);
	CHECK(f.prepare_calls == 0);
}

int main(void) {
	test_idle_cancel_zero();
	test_lookup_cancel_zero();
	test_start_switch_to_b();
	test_failure_retry();
	test_not_found();
	test_matching_active_id();
	test_stale_not_downloading();
	test_idle_no_work();

	if (failures) {
		fprintf(stderr, "test_streampage_prefetch: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_streampage_prefetch: ok\n");
	return 0;
}
