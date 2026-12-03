#include "streamcache_dash.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/system/decode/growfile.h"
#include "src/system/net/http.h"

// A segment URL can run past a kilobyte on YouTube Music; Tidal's is shorter
// but the shared buffer has to hold either.
#define DASH_URL_MAX 2048

bool streamcache_dash_pump(const streamcache_dash_t *d, int count, bool *finished) {
	*finished = false;

	// In long: the sum of two ints coming off the network can overflow, and a
	// negative limit ended the track before it began.
	long last = (long)d->start_number + (long)d->segment_count;

	int done_now = 0;
	while (count == 0 || done_now < count) {
		if ((long)*d->next_segment >= last) {
			*finished = true;
			return true;
		}
		if (d->current_generation() != d->generation) {
			return false;
		}

		char url[DASH_URL_MAX];
		if (!d->segment_url(d->stream, *d->next_segment, url, sizeof(url))) {
			fprintf(stderr, "%s: cannot build segment %d\n", d->label, *d->next_segment);
			return false;
		}

		char *body = NULL;
		size_t len = 0;
		if (!http_get(url, &body, &len, STREAMCACHE_DASH_SEGMENT_LIMIT, STREAMCACHE_DASH_TIMEOUT_SECS) || !body) {
			fprintf(stderr, "%s: segment %d did not arrive\n", d->label, *d->next_segment);
			free(body);
			return false;
		}
		if (len == 0) {
			// An empty segment is not a segment. Carrying on would leave a
			// silent gap in the middle of the track, in a file then marked
			// complete and never downloaded again.
			fprintf(stderr, "%s: segment %d empty\n", d->label, *d->next_segment);
			free(body);
			return false;
		}

		bool ok = mp4flac_segment(d->unwrap, (const uint8_t *)body, len);
		free(body);
		if (!ok) {
			return false;
		}

		fflush(*d->f);
		*d->done = d->unwrap->written;
		growfile_progress(d->path, *d->done);

		(*d->next_segment)++;
		done_now++;
	}
	return true;
}

streamcache_dash_result_t streamcache_dash_start(streamcache_dash_t *d) {
	// The init segment. Not audio: it carries the STREAMINFO, without which the
	// file is not a FLAC. If it does not arrive there is nothing to be done,
	// and saying so now beats discovering it at the first frame.
	char *init = NULL;
	size_t init_len = 0;
	if (!http_get(d->init_url, &init, &init_len, STREAMCACHE_DASH_SEGMENT_LIMIT, STREAMCACHE_DASH_TIMEOUT_SECS) ||
	    !init) {
		const char *why = http_last_error();
		if (why && why[0]) {
			d->set_error_raw(why);
		} else {
			d->set_error_key(d->cannot_reach_key);
		}
		free(init);
		return STREAMCACHE_DASH_OPEN_FAILED;
	}

	// Make room before starting, which needs an idea of how much the track will
	// take. A single file has Content-Length; DASH does not, so it is
	// estimated: a segment is about four seconds, and 24-bit FLAC runs about
	// half a megabyte per second. The estimate is coarse and deliberately high
	// -- pruning a little more than necessary costs a cover re-fetch, pruning
	// too little fills the user's card. prune(0) here would prune nothing at
	// all and let the cache grow past its ceiling.
	d->prune((long)d->segment_count * 2L * 1024L * 1024L);

	if (!d->open_output(d->opaque)) {
		free(init);
		return STREAMCACHE_DASH_OPEN_FAILED;
	}

	bool ok = mp4flac_begin(d->unwrap, *d->f, d->codecs, (const uint8_t *)init, init_len);
	free(init);
	if (!ok) {
		d->set_error_key(d->format_key);
		fclose(*d->f);
		*d->f = NULL;
		return STREAMCACHE_DASH_OPEN_FAILED;
	}
	*d->done = d->unwrap->written;
	*d->next_segment = d->start_number;

	growfile_announce(d->path, 0); // total unknown: it emerges as the file grows
	snprintf(d->out, d->out_size, "%.500s", d->path);

	// Prebuffer: a few segments in hand before the decoder starts. Each is
	// worth about four seconds.
	int head = STREAMCACHE_DASH_HEAD_SEGMENTS;
	if (head > d->segment_count) {
		head = d->segment_count;
	}

	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);

	bool finished = false;
	if (!streamcache_dash_pump(d, head, &finished)) {
		d->set_error_key(d->current_generation() != d->generation ? "download_cancelled" : "download_interrupted");
		return STREAMCACHE_DASH_PUMP_FAILED;
	}

	// If the first segments took more than a couple of seconds, the rest will
	// take as long per piece, which is worth telling the user.
	if (!finished) {
		struct timespec t1;
		clock_gettime(CLOCK_MONOTONIC, &t1);
		double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
		if (elapsed >= 2.0) {
			d->slow_start((int)elapsed);
		}
	}

	return finished ? STREAMCACHE_DASH_COMPLETE : STREAMCACHE_DASH_RUNNING;
}
