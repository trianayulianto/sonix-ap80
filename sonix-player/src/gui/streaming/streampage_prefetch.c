#include "streampage_prefetch.h"

#include <string.h>

void streampage_prefetch_init(streampage_prefetch_t *p, const streampage_prefetch_ops_t *ops) {
	memset(p, 0, sizeof(*p));
	p->ops = ops;
	pthread_mutex_init(&p->lock, NULL);
	pthread_cond_init(&p->ready, NULL);
}

// Set the wanted id and wake the worker when it actually moved.
void streampage_prefetch_want(streampage_prefetch_t *p, long id) {
	pthread_mutex_lock(&p->lock);
	if (id != p->want_id) {
		p->want_id = id;
		pthread_cond_broadcast(&p->ready);
	}
	pthread_mutex_unlock(&p->lock);
}

void streampage_prefetch_wake(streampage_prefetch_t *p) {
	pthread_mutex_lock(&p->lock);
	pthread_cond_broadcast(&p->ready);
	pthread_mutex_unlock(&p->lock);
}

bool streampage_prefetch_superseded(streampage_prefetch_t *p, long id) {
	pthread_mutex_lock(&p->lock);
	bool superseded = p->want_id != 0 && p->want_id != id;
	pthread_mutex_unlock(&p->lock);
	return superseded;
}

// The same-id retry pause: a track that just failed is not charged at once.
// The provider's pause is what keeps this off a tight loop.
static void retry_later(streampage_prefetch_t *p) {
	p->ops->retry_pause(p->ops->user);
}

// One worker decision. The caller has already seen a nonzero want_id.
bool streampage_prefetch_serve(streampage_prefetch_t *p) {
	const streampage_prefetch_ops_t *ops = p->ops;
	void *user = ops->user;

	pthread_mutex_lock(&p->lock);
	long id = p->want_id;
	pthread_mutex_unlock(&p->lock);
	if (id == 0) {
		return false;
	}

	if (id == p->failed_id && (uint32_t)(ops->tick(user) - p->failed_ms) < STREAMPAGE_PREFETCH_RETRY_MS) {
		retry_later(p);
		return true;
	}

	// The typed row is copied BEFORE the idle wait: a pointer into the list
	// that keeps changing must not survive the wait.
	if (!ops->take(user, id)) {
		ops->log_not_found(user, id);
		p->failed_id = id;
		p->failed_ms = ops->tick(user);
		pthread_mutex_lock(&p->lock);
		if (p->want_id == id) {
			p->want_id = 0;
		}
		pthread_mutex_unlock(&p->lock);
		return true;
	}

	ops->wait_idle(user);

	// While the slot was busy the request may have changed: any new id,
	// zero included, means this work is withdrawn.
	pthread_mutex_lock(&p->lock);
	bool moved_on = p->want_id != id;
	pthread_mutex_unlock(&p->lock);
	if (moved_on) {
		return true;
	}

	streampage_prefetch_result_t result = ops->prepare(user, id);
	if (result == STREAMPAGE_PREFETCH_NOT_FOUND) {
		ops->log_not_found(user, id);
		p->failed_id = id;
		p->failed_ms = ops->tick(user);
		pthread_mutex_lock(&p->lock);
		if (p->want_id == id) {
			p->want_id = 0;
		}
		pthread_mutex_unlock(&p->lock);
		return true;
	}

	if (result == STREAMPAGE_PREFETCH_FAILED) {
		ops->log_failed(user, id);
		p->failed_id = id;
		p->failed_ms = ops->tick(user);
	} else if (p->failed_id == id) {
		p->failed_id = 0;
	}

	// However it went, this request has been served: the watchdog recomputes on
	// its next pass.
	pthread_mutex_lock(&p->lock);
	if (p->want_id == id) {
		p->want_id = 0;
	}
	bool superseded = p->want_id != 0 && p->want_id != id;
	pthread_mutex_unlock(&p->lock);

	// If the request changed while the download was already starting, the work
	// just started is a zombie nobody else will stop. Only this provider's
	// downloads may be cancelled: another service may be playing right now.
	if (result == STREAMPAGE_PREFETCH_OK && superseded && ops->downloading(user, id)) {
		ops->log_stale(user, id);
		ops->abandon(user);
	}

	if (result == STREAMPAGE_PREFETCH_OK && !superseded) {
		ops->post_resume(user);
	}
	return true;
}

static void *prefetch_thread_main(void *arg) {
	streampage_prefetch_t *p = arg;
	p->ops->begin(p->ops->user);
	for (;;) {
		pthread_mutex_lock(&p->lock);
		while (p->want_id == 0) {
			pthread_cond_wait(&p->ready, &p->lock);
		}
		pthread_mutex_unlock(&p->lock);
		streampage_prefetch_serve(p);
	}
	return NULL;
}

void streampage_prefetch_submit(streampage_prefetch_t *p) {
	pthread_mutex_lock(&p->lock);
	if (!p->started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, prefetch_thread_main, p) == 0) {
			pthread_detach(thread);
			p->started = true;
		}
	}
	pthread_cond_broadcast(&p->ready);
	pthread_mutex_unlock(&p->lock);
}
