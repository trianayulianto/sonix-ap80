#include "qobuzcache.h"

#include "streamcache_fetch.h"
#include "streamcache_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <pthread.h>

#include "src/system/decode/growfile.h"
#include "src/system/net/http.h"
#include "src/system/streaming/streamturn.h"
#include "src/system/core/utils.h"
#include "src/system/core/lang.h"

#define FETCH_TIMEOUT_SECS 20
#define FETCH_CHUNK 32768

static streamcache_store_t store =
	STREAMCACHE_STORE_INIT("qobuzcache", "qobuz-art", QOBUZCACHE_MAX_BYTES, QOBUZCACHE_CLEAR_EVERY);
#define cache_dir store.dir

// The reason a download failed, for the page to show.
//
// Every error exit here records what happened, so that no card, no network and
// a full card do not all reach the page as one "download failed".
static __thread char last_error[192];

const char *qobuzcache_last_error(void) { return last_error; }

static void set_error(const char *what) { snprintf(last_error, sizeof(last_error), "%s", what ? what : ""); }

void qobuzcache_abandon_all(void);

// Registers with the shared turn once, at the first opportunity: from then on
// a track requested from Tidal knows how to make a Qobuz download let go, and
// vice versa.
static void register_abandon_once(void) {
	static bool done;
	if (!done) {
		done = true;
		streamturn_register_abandon(qobuzcache_abandon_all);
	}
}

void qobuzcache_set_root(const char *sd_root) {
	register_abandon_once();
	streamcache_store_set_root(&store, sd_root, QOBUZCACHE_DIR);
}

bool qobuzcache_ready(void) { return streamcache_store_ready(&store); }

// Extension from the MIME type. The decoder picks its path from the extension:
// nothing opens a FLAC named .bin.
static const char *extension_for(const char *mime) {
	if (!mime || !*mime) {
		return "flac";
	}
	if (strstr(mime, "mpeg") || strstr(mime, "mp3")) {
		return "mp3";
	}
	if (strstr(mime, "mp4") || strstr(mime, "m4a") || strstr(mime, "aac")) {
		return "m4a";
	}
	if (strstr(mime, "wav")) {
		return "wav";
	}
	return "flac";
}

static void path_with_ext(long track_id, const char *ext, char *out, size_t size) {
	char id[32];
	snprintf(id, sizeof(id), "%ld", track_id);
	streamcache_store_path(&store, id, ext, out, size);
}

void qobuzcache_path(long track_id, const char *mime, char *out, size_t size) {
	path_with_ext(track_id, extension_for(mime), out, size);
}

static void marker_path(const char *path, char *out, size_t size) {
	streamcache_store_marker_path(path, out, size);
}

static bool have_file(const char *path, char *out, size_t size) {
	return streamcache_store_have_file(path, out, size);
}

bool qobuzcache_has(long track_id, const char *mime, char *out, size_t size) {
	char path[512];
	qobuzcache_path(track_id, mime, path, sizeof(path));
	if (!path[0]) {
		return false;
	}
	return have_file(path, out, size);
}

bool qobuzcache_find(long track_id, char *out, size_t size) {
	static const char *const MIMES[] = {"audio/flac", "audio/mpeg", "audio/mp4", "audio/wav"};
	for (size_t i = 0; i < sizeof(MIMES) / sizeof(MIMES[0]); i++) {
		if (qobuzcache_has(track_id, MIMES[i], out, size)) {
			return true;
		}
	}
	if (out && size) {
		out[0] = '\0';
	}
	return false;
}

static bool ensure_dir(void) { return streamcache_store_ensure_dir(&store); }

long qobuzcache_bytes(void) { return (long)streamcache_store_bytes(&store); }

static void prune(long keep_room_for) { streamcache_store_prune(&store, keep_room_for); }

void qobuzcache_set_protected(const char *const *paths, int count) {
	streamcache_store_set_protected(&store, paths, count);
}

void qobuzcache_clear(void) { streamcache_store_clear(&store, false); }

void qobuzcache_note_played(const char *path) { streamcache_store_note_played(&store, path); }

void qobuzcache_clear_on_exit(void) { streamcache_store_clear_on_exit(&store); }

// Reads one key back out of the tags sidecar. Returns false when it is absent.
static bool read_tag(const char *path, const char *key, char *out, size_t size) {
	return streamcache_store_read_tag(path, key, out, size);
}

bool qobuzcache_album_id(const char *path, char *out, size_t size) {
	if (!qobuzcache_owns(path)) {
		if (out && size) {
			out[0] = '\0';
		}
		return false;
	}
	return read_tag(path, "album_id", out, size);
}

// The Qobuz track id from the local path: the file name is nothing but the id
// ("12345678.flac"), so it maps back without keeping state anywhere. Returns 0
// when the path is not from this cache or the name is not a number.
long qobuzcache_track_id(const char *path) {
	if (!qobuzcache_owns(path)) {
		return 0;
	}
	const char *name = strrchr(path, '/');
	name = name ? name + 1 : path;
	if (*name < '0' || *name > '9') {
		return 0;
	}
	char *end = NULL;
	long id = strtol(name, &end, 10);
	// The digits must be followed by the extension's dot: "12.flac" yes,
	// "12abc.flac" no.
	if (!end || *end != '.' || id <= 0) {
		return 0;
	}
	return id;
}

// ---------------------------------------------------------------------------
// downloading
//
// A track is written straight to its final name, not to a temporary renamed at
// the end: the decoder opens it while it grows, and a rename partway would
// swap the file under it. Completeness is recorded by an empty marker
// alongside, removed only once everything has arrived.
// ---------------------------------------------------------------------------

typedef struct {
	long track_id;
	char path[512];
	char marker[544];
	http_stream_t stream;
	FILE *f;
	long done;
	long total;
	unsigned generation;
} download_t;

// The generation counter, the active stream and the network flags are shared
// with the other caches; the turn is device-wide (streamturn.c).
static streamcache_fetch_t fetch = STREAMCACHE_FETCH_INIT("qobuzcache", "qobuz download");

static void busy_acquire(void) { streamcache_fetch_acquire(); }
static void busy_release(void) { streamcache_fetch_release_turn(); }

void qobuzcache_set_slow_start_cb(void (*cb)(int seconds)) { streamcache_fetch_set_slow_start_cb(&fetch, cb); }

void qobuzcache_wait_idle(void) { streamcache_fetch_wait_idle(); }

long qobuzcache_downloading_id(void) { return (long)streamcache_fetch_active_id(&fetch); }

void qobuzcache_set_network_wanted(bool wanted) { streamcache_fetch_set_network_wanted(&fetch, wanted); }
bool qobuzcache_network_wanted(void) { return streamcache_fetch_network_wanted(&fetch); }

void qobuzcache_abandon_all(void) { streamcache_fetch_abandon_all(&fetch); }

static unsigned current_generation(void) { return streamcache_fetch_generation(&fetch); }

// Stops advertising this track as downloading. Call on every path that exits
// without having downloaded anything: the id is published as soon as the turn
// is taken (see qobuzcache_start), so a failed start would leave it lying, and
// whoever believes it waits for a file that is not coming.
static void clear_active(long track_id) { streamcache_fetch_clear_active(&fetch, track_id); }

// Closes everything and records how it ended for readers of the file.
static void download_end(download_t *d, bool ok) {
	// The stream is about to die: take it out of view of whoever might jolt it
	// first, close it second. The other order is a wake on freed memory.
	streamcache_fetch_release(&fetch, &d->stream, d->track_id);

	if (d->f) {
		if (fclose(d->f) != 0) {
			ok = false;
		}
		d->f = NULL;
	}
	http_stream_close(&d->stream);

	// Less arrived than the server promised: this is not a usable file.
	if (ok && d->total > 0 && d->done != d->total) {
		fprintf(stderr, "qobuzcache: %ld cut short at %ld of %ld bytes\n", d->track_id, d->done, d->total);
		ok = false;
	}
	if (ok && d->done == 0) {
		ok = false;
	}

	growfile_finish(d->path, ok);

	if (ok) {
		remove(d->marker); // complete now
		printf("qobuzcache: %ld complete (%ld KB)\n", d->track_id, d->done / 1024);
	} else {
		// The marker stays: next time qobuzcache_has() says no and the track
		// is downloaded again instead of playing half of it.
		printf("qobuzcache: %ld not completed\n", d->track_id);
	}

	// Release the turn last, not as soon as the stream is closed: while the
	// marker is still there the track counts as incomplete, so anyone waiting
	// for the turn would start re-downloading what has just finished. This call
	// must stay below the remove().
	busy_release();

	free(d);
}

// Writes until `until` bytes are on disk (or, with until == 0, to the end of
// the stream). Returns false when it went wrong.
static bool download_pump(download_t *d, long until, bool *finished) {
	char buf[FETCH_CHUNK];
	*finished = false;

	while (d->done < until || until == 0) {
		if (current_generation() != d->generation) {
			return false; // something else is playing now
		}

		int n = http_stream_read(&d->stream, buf, (int)sizeof(buf));
		if (n < 0) {
			return false;
		}
		if (n == 0) {
			*finished = true;
			return true;
		}
		if (fwrite(buf, 1, (size_t)n, d->f) != (size_t)n) {
			fprintf(stderr, "qobuzcache: write failed (card full?)\n");
			return false;
		}

		// Flush before announcing the progress: without it a reader would go
		// looking on disk for bytes still sitting in the stdio buffer.
		fflush(d->f);
		d->done += n;
		growfile_progress(d->path, d->done);

		if (until == 0 && *finished) {
			break;
		}
	}
	return true;
}

// The rest of the download, after playback has started.
static void *download_thread(void *arg) {
	// Background priority, like every other worker: there is one core, and a
	// thread writing to the card at full priority takes it away from the UI.
	// That was half the reason the UI stuttered.
	thread_be_background("qobuz download");

	download_t *d = arg;
	bool finished = false;
	bool ok = download_pump(d, 0, &finished);
	download_end(d, ok && finished);
	return NULL;
}

bool qobuzcache_start(long track_id, const char *url, const char *mime, int duration_secs, char *out, size_t size) {
	if (!out || size == 0) {
		return false;
	}
	out[0] = '\0';
	set_error("");

	if (!qobuzcache_ready()) {
		fprintf(stderr, "qobuzcache: no card to write to\n");
		set_error(tr("download_no_card"));
		return false;
	}
	if (!url || !*url) {
		set_error(tr("qobuz_no_track_address"));
		return false;
	}

	// Already fully downloaded: no network, no wait.
	if (qobuzcache_has(track_id, mime, out, size)) {
		return true;
	}

	if (!ensure_dir()) {
		set_error(tr("cache_folder_failed"));
		return false;
	}

	download_t *d = calloc(1, sizeof(*d));
	if (!d) {
		set_error(tr("out_of_memory"));
		return false;
	}
	d->track_id = track_id;
	qobuzcache_path(track_id, mime, d->path, sizeof(d->path));
	marker_path(d->path, d->marker, sizeof(d->marker));

	// This track is already coming down, and it is the one playing.
	//
	// Starting again would reopen the file for writing -- that is, truncate it
	// -- under the decoder reading it. Tapping the same track twice means
	// wanting to hear it, not to restart it, so return the path already in use.
	if (growfile_is_growing(d->path)) {
		snprintf(out, size, "%.500s", d->path);
		free(d);
		return true;
	}

	// One at a time: if another download is running, wait for the turn.
	//
	// Do not abandon the running one from here, tempting as it is: prefetch
	// also calls this function, for the track after the one playing.
	// Abandoning here would mean reading ahead interrupts the download of the
	// track being played -- the opposite of what is wanted. Abandoning is done
	// by whoever received a user command, which is the page: see
	// streamturn_abandon_all().
	busy_acquire();

	// Take the generation AFTER the wait: a value read before it would be stale
	// by the time the turn arrives, and a track change that happened during the
	// wait would cancel this download the moment it starts.
	d->generation = current_generation();

	// Publish the track id immediately, not once the connection is up.
	//
	// The other publication point further down sits after http_stream_open(),
	// that is after the full round of DNS, TCP, TLS and request -- easily a
	// couple of seconds. Until the id is out, qobuzcache_downloading_id()
	// answers zero for a track that is very much downloading, and callers act
	// on that: the player reports the file as missing, and prefetch abandons
	// the connection being opened for the very track it wants.
	//
	// The stream pointer stays NULL until it really exists: abandoners read it
	// to shut the socket down, and the generation counter alone is enough to
	// stop a download in the meantime.
	streamcache_fetch_publish_id(&fetch, d->track_id);

	if (!http_stream_open(&d->stream, url, FETCH_TIMEOUT_SECS)) {
		const char *why = http_last_error();
		fprintf(stderr, "qobuzcache: %ld does not open%s%s\n", track_id, why && why[0] ? ": " : "",
				why && why[0] ? why : "");
		set_error(why && why[0] ? why : tr("qobuz_cannot_reach_qobuz"));
		clear_active(d->track_id);
		busy_release();
		free(d);
		return false;
	}

	d->total = d->stream.content_length;
	prune(d->total > 0 ? d->total : 0);

	// The marker before the file: if power is lost between the two lines, an
	// orphan marker (which does nothing) beats an incomplete file that looks
	// good.
	FILE *marker = fopen(d->marker, "wb");
	if (marker) {
		fclose(marker);
	}

	d->f = fopen(d->path, "wb");
	if (!d->f) {
		fprintf(stderr, "qobuzcache: %s does not open for writing: %s\n", d->path, strerror(errno));
		set_error(errno == ENOSPC ? tr("card_full") : tr("card_write_failed"));
		http_stream_close(&d->stream);
		clear_active(d->track_id);
		busy_release();
		free(d);
		return false;
	}

	// From here on this is the download in progress, and an abandon must be
	// able to shut its socket down (see qobuzcache_abandon_all).
	streamcache_fetch_publish_stream(&fetch, &d->stream, d->track_id);

	growfile_announce(d->path, d->total);

	// --- prebuffer, measured rather than guessed -----------------------------
	//
	// A fixed number cannot work: half a megabyte is twelve seconds of an MP3
	// and not even one of a 24/176.4 track. What matters is not how much has
	// been downloaded but whether the download keeps up with playback.
	//
	// So a first chunk is downloaded and timed, which gives the network rate.
	// With R the rate the track consumes (bytes per second) and M the measured
	// one, starting with H bytes in hand the reserve at time t is
	// H + (M - R)t, and the download finishes at t = (total - H)/M. For the
	// reserve not to run out first:
	//
	//     H >= total * (1 - M/R)
	//
	// If the network is faster than the track (M >= R) a sliver is enough. If
	// it is slower, the formula says exactly how much must be in hand before
	// starting -- and if it is much slower it says "all of it", which is true.
	long want = STREAM_PREBUFFER;
	if (d->total > 0 && d->total < want) {
		want = d->total;
	}

	long probe = want < STREAM_PROBE ? want : STREAM_PROBE;
	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);

	bool finished = false;
	if (!download_pump(d, probe, &finished)) {
		set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		return false;
	}

	if (!finished && d->total > 0 && duration_secs > 0) {
		struct timespec t1;
		clock_gettime(CLOCK_MONOTONIC, &t1);
		double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;

		// Under a third of a second the measurement is not a measurement: the
		// first chunk can arrive all at once out of the socket buffer and make
		// the network look ten times faster than it is. Better no figure than
		// a false one; the seconds-based floor below stands on its own.
		double measured = elapsed > 0.3 ? d->done / elapsed : 0.0;
		double required = (double)d->total / duration_secs;

		// The floor: a few seconds of music in hand regardless, even when the
		// network looks very fast. It keeps the network's first hiccup from
		// stopping playback right after it starts.
		if (required > 0) {
			long floor_bytes = (long)(required * STREAM_HEAD_SECS);
			if (floor_bytes > want) {
				want = floor_bytes;
			}
			if (want > d->total) {
				want = d->total;
			}
		}

		if (measured > 0 && required > 0) {
			// A fifth of margin: a measurement over one chunk is noisy, and a
			// wobbling network must not start a track that will stall at once.
			double head = (double)d->total * (1.0 - measured / (required * 1.2));

			// Capped, though. Without a cap, on a network slower than the
			// track this formula asks for nearly the whole file -- minutes of
			// waiting before the first note. The refill in audio.c makes
			// "never stall" unnecessary: start with little and, if the network
			// cannot keep up, pause briefly to build a reserve. See
			// qobuzcache.h.
			double cap = required * STREAM_HEAD_MAX_SECS;
			if (head > cap) {
				head = cap;
			}
			if (head > want) {
				want = (long)head;
			}
			if (want > d->total) {
				want = d->total;
			}
			printf("qobuzcache: %ld needs %.0f KB/s, the network gives %.0f -> starting with %ld KB of %ld\n", track_id,
				   required / 1024, measured / 1024, want / 1024, d->total / 1024);

			// If the wait is measured in seconds, tell the user.
			int wait_secs = (int)((want - d->done) / measured);
			if (wait_secs >= 2) {
				streamcache_fetch_slow_start(&fetch, wait_secs);
			}
		}
	}

	if (!finished && d->done < want && !download_pump(d, want, &finished)) {
		set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		return false;
	}

	if (finished) {
		// Short track: all of it is already here.
		snprintf(out, size, "%.500s", d->path);
		download_end(d, true);
		return true;
	}

	snprintf(out, size, "%.500s", d->path);

	// Both numbers are taken before starting the thread: from that moment `d`
	// belongs to it, and a short file can finish downloading and free it before
	// any line below could read them.
	long started_done = d->done;
	long started_total = d->total;

	pthread_t thread;
	if (pthread_create(&thread, NULL, download_thread, d) != 0) {
		set_error(tr("cannot_start_the_download"));
		download_end(d, false); // also releases the turn
		out[0] = '\0';
		return false;
	}
	pthread_detach(thread);

	printf("qobuzcache: %ld starts at %ld KB of %ld KB\n", track_id, started_done / 1024,
		   started_total > 0 ? started_total / 1024 : 0);
	return true;
}

// ---------------------------------------------------------------------------
// sidecar files: what the API knows and the audio file does not
// ---------------------------------------------------------------------------

const char *qobuzcache_dir(void) { return cache_dir[0] ? cache_dir : NULL; }

bool qobuzcache_owns(const char *path) {
	return path && cache_dir[0] && strncmp(path, cache_dir, strlen(cache_dir)) == 0;
}

void qobuzcache_write_sidecars(long track_id, const char *mime, const char *title, const char *artist,
							   const char *album, const char *album_id, int track_number, const char *cover_url) {
	if (!qobuzcache_ready()) {
		return;
	}

	char path[512];
	qobuzcache_path(track_id, mime, path, sizeof(path));
	if (!path[0]) {
		return;
	}

	char tags[544];
	snprintf(tags, sizeof(tags), "%.500s.tags", path);

	// Atomic write: a temporary file first, then rename(). fopen(.., "w")
	// straight onto the .tags truncates it to zero before writing, and anyone
	// reading the metadata at that instant -- device_state at track start,
	// from another thread -- sees an empty file and falls back to the file
	// name. A rename within the same filesystem is indivisible: either the old
	// file or the new one is seen, never a half-written one.
	char tags_tmp[560];
	snprintf(tags_tmp, sizeof(tags_tmp), "%s.tmp", tags);
	FILE *f = fopen(tags_tmp, "w");
	if (f) {
		// Deliberately dumb format: one line per field, key and value
		// separated by an equals sign. metadata.c reads it back in thirty
		// lines and a human can read it without tools.
		fprintf(f, "title=%s\n", title ? title : "");
		fprintf(f, "artist=%s\n", artist ? artist : "");
		fprintf(f, "album=%s\n", album ? album : "");
		// The album id is not a tag and is never displayed: it is what "show
		// album" in the player needs to know which Qobuz album to open. The
		// name is not enough, since different albums share a title.
		fprintf(f, "album_id=%s\n", album_id ? album_id : "");
		fprintf(f, "track=%d\n", track_number);
		fclose(f);
		if (rename(tags_tmp, tags) != 0) {
			remove(tags_tmp);
		}
	}

	if (!cover_url || !*cover_url) {
		return;
	}

	// The cover takes the track's name: the cover loader already looks for
	// "<track name>.jpg" next to the file, so it needs no extra rule.
	char cover[544];
	const char *dot = strrchr(path, '.');
	snprintf(cover, sizeof(cover), "%.*s.jpg", dot ? (int)(dot - path) : (int)strlen(path), path);

	struct stat st;
	if (stat(cover, &st) == 0 && st.st_size > 0) {
		return; // already downloaded
	}

	char *body = NULL;
	size_t len = 0;
	if (!http_get(cover_url, &body, &len, 4 * 1024 * 1024, FETCH_TIMEOUT_SECS) || !body) {
		return;
	}

	FILE *img = fopen(cover, "wb");
	if (img) {
		fwrite(body, 1, len, img);
		fclose(img);
	}
	free(body);
}
