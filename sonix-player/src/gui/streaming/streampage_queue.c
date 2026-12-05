#include "streampage_queue.h"

#include <string.h>

void streampage_queue_init(streampage_queue_t *q, const streampage_queue_ops_t *ops) {
	memset(q, 0, sizeof(*q));
	q->ops = ops;
}

void streampage_queue_tick(streampage_queue_t *q) {
	const streampage_queue_ops_t *ops = q->ops;
	void *user = ops->user;

	// A queue that is a library list holds no cache files, and walking it here
	// would be a database read per entry, once a second, for nothing. The
	// bookkeeping below still has to run: something was very likely being
	// waited for when the user started that list, and the flag keeping Wi-Fi
	// awake is only ever lowered here.
	bool library_queue = ops->library_backed(user);
	if (library_queue) {
		ops->set_protected(user, NULL, 0);
		ops->set_waiting(user, false);
	}

	// Nothing further is asked of the network while the Wi-Fi transfer is on:
	// the track would land on a card a server outside this process is writing,
	// and the wait it feeds is a wait to start playing, which is what
	// switching the transfer on put a stop to. The queued files stay protected
	// below either way -- they are still the queue.
	bool transfer_on = ops->transfer_on(user);
	if (transfer_on) {
		ops->set_waiting(user, false);
	}

	int count = ops->count(user);
	int current = ops->current(user);

	const char *paths[STREAMPAGE_QUEUE_MAX_PROTECTED];
	int protect = 0;
	for (int i = current; !library_queue && i >= 0 && i < count && protect < STREAMPAGE_QUEUE_MAX_PROTECTED; i++) {
		if (ops->path_at(user, i, q->paths[protect], sizeof(q->paths[0]))) {
			paths[protect] = q->paths[protect];
			protect++;
		}
	}
	if (!library_queue) {
		ops->set_protected(user, paths, protect);
	}

	// The first missing one in the window, `current` included: if that one is
	// missing, it is what playback is waiting for.
	//
	// The identifier is read from the PATH the queue gives for that position --
	// the queue is what knows its own order, shuffle included.
	long want_id = 0;
	if (!library_queue && !transfer_on && current >= 0 && ops->have_tracks(user)) {
		for (int i = current; i <= current + STREAMPAGE_QUEUE_AHEAD && i < count && want_id == 0; i++) {
			char path[STREAMPAGE_QUEUE_PATH_MAX];
			if (!ops->path_at(user, i, path, sizeof(path)) || !ops->owns(user, path)) {
				continue;
			}
			long id = ops->track_id(user, path);
			if (id != 0 && !ops->cached(user, id)) {
				want_id = id;
			}
		}
	}

	ops->set_want_id(user, want_id);

	// The wait only holds while the queue really points at a provider track. If
	// something else has been started meanwhile the flag would stay raised
	// forever: nothing consumes it, and it keeps Wi-Fi awake.
	if (ops->waiting(user)) {
		int index = ops->current(user);
		char wanted[STREAMPAGE_QUEUE_PATH_MAX];
		if (index >= 0 && ops->path_at(user, index, wanted, sizeof(wanted)) && !ops->owns(user, wanted)) {
			ops->set_waiting(user, false);
		}
	}

	// This is the only place that recomputes the flag keeping Wi-Fi awake, once
	// a second. Those that raise it do so immediately so as not to leave a
	// second-long gap; lowering it is this pass's job.
	ops->set_network_wanted(user, want_id != 0 || ops->waiting(user));
}
