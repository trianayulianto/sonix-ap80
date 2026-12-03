#include "tidalcache.h"

#include "streamcache_dash.h"
#include "streamcache_fetch.h"
#include "streamcache_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <pthread.h>

#include "src/system/decode/growfile.h"
#include "src/system/net/http.h"
#include "src/system/library/mp4flac.h"
#include "src/system/streaming/streamturn.h"
#include "src/system/core/utils.h"
#include "src/system/core/lang.h"

#define FETCH_TIMEOUT_SECS 20
#define FETCH_CHUNK 32768

static streamcache_store_t store =
	STREAMCACHE_STORE_INIT("tidalcache", "tidal-art", TIDALCACHE_MAX_BYTES, TIDALCACHE_CLEAR_EVERY);
#define cache_dir store.dir

static __thread char last_error[192];

const char *tidalcache_last_error(void) { return last_error; }

static void set_error(const char *what) { snprintf(last_error, sizeof(last_error), "%s", what ? what : ""); }

void tidalcache_abandon_all(void);

// Registers with the shared turn once, at the first opportunity: from then on
// a track requested from Qobuz knows how to make a Tidal download let go, and
// vice versa.
static void register_abandon_once(void) {
	static bool done;
	if (!done) {
		done = true;
		streamturn_register_abandon(tidalcache_abandon_all);
	}
}

void tidalcache_set_root(const char *sd_root) {
	register_abandon_once();
	streamcache_store_set_root(&store, sd_root, TIDALCACHE_DIR);
}

bool tidalcache_ready(void) { return streamcache_store_ready(&store); }

// The extension from the MIME type. The decoder picks by extension: nothing
// will open a FLAC called .bin.
static const char *extension_for(const char *mime) {
	if (!mime || !*mime) {
		return "flac";
	}
	if (strstr(mime, "mpeg") || strstr(mime, "mp3")) {
		return "mp3";
	}
	if (strstr(mime, "flac")) {
		return "flac";
	}
	if (strstr(mime, "mp4") || strstr(mime, "m4a") || strstr(mime, "aac")) {
		return "m4a";
	}
	return "flac";
}

// For a real stream the codec is checked before the container, which is where
// Tidal differs from Qobuz: a DASH manifest declares mimeType "audio/mp4" even
// when FLAC is inside, because MP4 is only the wrapper. After mp4flac the
// wrapper is gone and the file is a .flac for all purposes -- calling it .m4a
// would hand it to the wrong decoder.
const char *tidalcache_extension(const tidal_stream_t *stream) {
	if (!stream) {
		return "flac";
	}
	if (stream->kind == TIDAL_STREAM_DASH) {
		return mp4flac_extension_for(stream->codecs);
	}
	if (stream->codecs[0] && (strncmp(stream->codecs, "flac", 4) == 0 || strncmp(stream->codecs, "fLaC", 4) == 0)) {
		return "flac";
	}
	return extension_for(stream->mime);
}

static void path_with_ext(long track_id, const char *ext, char *out, size_t size) {
	char id[32];
	snprintf(id, sizeof(id), "%ld", track_id);
	streamcache_store_path(&store, id, ext, out, size);
}

void tidalcache_path(long track_id, const char *mime, char *out, size_t size) {
	path_with_ext(track_id, extension_for(mime), out, size);
}

static void marker_path(const char *path, char *out, size_t size) {
	streamcache_store_marker_path(path, out, size);
}

static bool have_file(const char *path, char *out, size_t size) {
	return streamcache_store_have_file(path, out, size);
}

bool tidalcache_has(long track_id, const char *mime, char *out, size_t size) {
	char path[512];
	tidalcache_path(track_id, mime, path, sizeof(path));
	if (!path[0]) {
		return false;
	}
	return have_file(path, out, size);
}

bool tidalcache_find(long track_id, char *out, size_t size) {
	if (!tidalcache_ready()) {
		if (out && size) {
			out[0] = '\0';
		}
		return false;
	}
	static const char *const EXTS[] = {"flac", "m4a", "mp3"};
	for (size_t i = 0; i < sizeof(EXTS) / sizeof(EXTS[0]); i++) {
		char path[512];
		path_with_ext(track_id, EXTS[i], path, sizeof(path));
		if (have_file(path, out, size)) {
			return true;
		}
	}
	if (out && size) {
		out[0] = '\0';
	}
	return false;
}

static bool ensure_dir(void) { return streamcache_store_ensure_dir(&store); }

long tidalcache_bytes(void) { return (long)streamcache_store_bytes(&store); }

static void prune(long keep_room_for) { streamcache_store_prune(&store, keep_room_for); }

void tidalcache_set_protected(const char *const *paths, int count) {
	streamcache_store_set_protected(&store, paths, count);
}

void tidalcache_clear(void) { streamcache_store_clear(&store, false); }

void tidalcache_note_played(const char *path) { streamcache_store_note_played(&store, path); }

void tidalcache_clear_on_exit(void) { streamcache_store_clear_on_exit(&store); }

// Reads one key back from the tags sidecar. False when it is not there.
static bool read_tag(const char *path, const char *key, char *out, size_t size) {
	return streamcache_store_read_tag(path, key, out, size);
}

const char *tidalcache_dir(void) { return streamcache_store_dir(&store); }

bool tidalcache_owns(const char *path) { return streamcache_store_owns(&store, path); }

bool tidalcache_album_id(const char *path, char *out, size_t size) {
	if (!tidalcache_owns(path)) {
		if (out && size) {
			out[0] = '\0';
		}
		return false;
	}
	return read_tag(path, "album_id", out, size);
}

long tidalcache_track_id(const char *path) {
	if (!tidalcache_owns(path)) {
		return 0;
	}
	const char *name = strrchr(path, '/');
	name = name ? name + 1 : path;
	if (*name < '0' || *name > '9') {
		return 0;
	}
	char *end = NULL;
	long id = strtol(name, &end, 10);
	// The digits must be followed by the extension's dot: "12.flac" counts,
	// "12abc.flac" does not.
	if (!end || *end != '.' || id <= 0) {
		return 0;
	}
	return id;
}

void tidalcache_write_sidecars(long track_id, const char *mime, const char *title, const char *artist,
							   const char *album, const char *album_id, int track_number, const char *cover_url) {
	if (!tidalcache_ready()) {
		return;
	}

	// The real file, not the one the MIME type would suggest.
	//
	// For a hi-res track the two differ: the DASH manifest declares
	// "audio/mp4" (the wrapper), but after mp4flac the wrapper is gone and the
	// file on the card is named .flac. Trusting the MIME type would put the
	// tags in "<id>.m4a.tags", which nothing reads.
	char path[512];
	if (!tidalcache_find(track_id, path, sizeof(path))) {
		tidalcache_path(track_id, mime, path, sizeof(path));
	}
	if (!path[0]) {
		return;
	}

	char tags[544];
	snprintf(tags, sizeof(tags), "%.500s.tags", path);

	// Atomic write: a temporary file first, then rename(). fopen(.., "w")
	// straight onto the .tags truncates it to zero before writing, and a
	// reader of the metadata at that instant -- device_state at track start,
	// on another thread -- would find an empty file.
	char tags_tmp[560];
	snprintf(tags_tmp, sizeof(tags_tmp), "%s.tmp", tags);
	FILE *f = fopen(tags_tmp, "w");
	if (f) {
		fprintf(f, "title=%s\n", title ? title : "");
		fprintf(f, "artist=%s\n", artist ? artist : "");
		fprintf(f, "album=%s\n", album ? album : "");
		fprintf(f, "album_id=%s\n", album_id ? album_id : "");
		fprintf(f, "track=%d\n", track_number);
		// The size the cover beside it was fetched at: this is how a changed
		// setting is noticed and the cover re-fetched.
		fprintf(f, "cover_px=%d\n", tidal_cover_px());
		fclose(f);
		if (rename(tags_tmp, tags) != 0) {
			remove(tags_tmp);
		}
	}

	if (!cover_url || !*cover_url) {
		return;
	}

	// The name stays "<id>.jpg", and has to.
	//
	// Putting the size in the name -- "<id>-480.jpg" -- would make a size
	// change a new file, but the cover is looked up by albumart.c, which next
	// to the track looks for an image with the track's own name minus the
	// extension: "<id>.flac" -> "<id>.jpg". With the size glued to the name
	// that match fails and no cover is found at all, trading "a bit soft" for
	// "nothing".
	//
	// The size is recorded in the tags file next door instead. If the recorded
	// size is not the one being asked for now, the cover is fetched again, so
	// changing `[tidal] cover_size` also applies to tracks already cached.
	char cover[544];
	const char *dot = strrchr(path, '.');
	snprintf(cover, sizeof(cover), "%.*s.jpg", dot ? (int)(dot - path) : (int)strlen(path), path);

	int want_px = tidal_cover_px();
	char had[16] = "";
	bool same_size = read_tag(path, "cover_px", had, sizeof(had)) && atoi(had) == want_px;

	struct stat st;
	if (same_size && stat(cover, &st) == 0 && st.st_size > 0) {
		return; // already fetched, and at this size
	}

	char *body = NULL;
	size_t len = 0;
	if (!http_get(cover_url, &body, &len, 4 * 1024 * 1024, FETCH_TIMEOUT_SECS) || !body) {
		const char *why = http_last_error();
		fprintf(stderr, "tidalcache: cover '%s' not downloaded: %s\n", cover_url,
				why && why[0] ? why : "no reason given");
		return;
	}

	FILE *img = fopen(cover, "wb");
	if (img) {
		fwrite(body, 1, len, img);
		fclose(img);
	}
	free(body);
}

// ---------------------------------------------------------------------------
// downloading
//
// Two shapes, and they really are different.
//
//   FILE   one socket, opened and held open, read in chunks. Same as Qobuz.
//   DASH   one request per segment, each complete, the content handed to
//          mp4flac, which unwraps it into the file.
//
// What does not change is what the rest of the player sees: a growing file,
// announced to growfile, openable by the decoder before it is finished.
// ---------------------------------------------------------------------------

typedef struct {
	long track_id;
	char path[512];
	char marker[544];
	FILE *f;
	long done;	// bytes written to the file
	long total; // bytes expected, 0 when unknown
	unsigned generation;

	tidal_stream_t stream;

	// FILE
	http_stream_t http;
	bool http_open;

	// DASH
	mp4flac_t unwrap;
	int next_segment; // the next one to request, in Tidal's numbering
} download_t;

static streamcache_fetch_t fetch = STREAMCACHE_FETCH_INIT("tidalcache", "tidal download");

void tidalcache_set_slow_start_cb(void (*cb)(int seconds)) { streamcache_fetch_set_slow_start_cb(&fetch, cb); }

void tidalcache_wait_idle(void) { streamcache_fetch_wait_idle(); }

long tidalcache_downloading_id(void) { return (long)streamcache_fetch_active_id(&fetch); }

void tidalcache_set_network_wanted(bool wanted) { streamcache_fetch_set_network_wanted(&fetch, wanted); }
bool tidalcache_network_wanted(void) { return streamcache_fetch_network_wanted(&fetch); }

void tidalcache_abandon_all(void) { streamcache_fetch_abandon_all(&fetch); }

static unsigned current_generation(void) { return streamcache_fetch_generation(&fetch); }

static void download_end(download_t *d, bool ok) {
	// The stream is about to die: take it out of sight of anything that might
	// tug it first, and only then close it.
	streamcache_fetch_release(&fetch, &d->http, d->track_id);

	if (d->f) {
		if (fclose(d->f) != 0) {
			ok = false;
		}
		d->f = NULL;
	}
	if (d->http_open) {
		http_stream_close(&d->http);
		d->http_open = false;
	}

	if (ok && d->stream.kind == TIDAL_STREAM_FILE && d->total > 0 && d->done != d->total) {
		fprintf(stderr, "tidalcache: %ld cut short at %ld of %ld bytes\n", d->track_id, d->done, d->total);
		ok = false;
	}
	// On DASH the file starts with a locally written header, so it is never
	// empty even when not one sample arrived. The right comparison is against
	// that header: a file still exactly its length got no music, and marking
	// it complete would keep a silent track in the cache forever, never
	// downloaded again.
	if (ok && d->stream.kind == TIDAL_STREAM_DASH && d->done <= d->unwrap.header_bytes) {
		fprintf(stderr, "tidalcache: %ld brought no samples\n", d->track_id);
		ok = false;
	}
	if (ok && d->done == 0) {
		ok = false;
	}

	growfile_finish(d->path, ok);

	if (ok) {
		remove(d->marker); // complete now
		printf("tidalcache: %ld complete (%ld KB)\n", d->track_id, d->done / 1024);
	} else {
		// The marker is left in place: next time round the track counts as
		// incomplete and is downloaded again instead of playing half of it.
		printf("tidalcache: %ld not completed\n", d->track_id);
	}

	// The turn is released last, not as soon as the stream is closed: while
	// the marker is still there the track counts as incomplete, and whoever
	// was waiting for the turn would start downloading what has just finished
	// downloading.
	streamturn_release();

	free(d);
}

// --- the FILE shape --------------------------------------------------------

static bool pump_file(download_t *d, long until, bool *finished) {
	char buf[FETCH_CHUNK];
	*finished = false;

	while (d->done < until || until == 0) {
		if (current_generation() != d->generation) {
			return false; // something else is playing now
		}

		int n = http_stream_read(&d->http, buf, (int)sizeof(buf));
		if (n < 0) {
			return false;
		}
		if (n == 0) {
			*finished = true;
			return true;
		}
		if (fwrite(buf, 1, (size_t)n, d->f) != (size_t)n) {
			fprintf(stderr, "tidalcache: write failed (card full?)\n");
			return false;
		}

		// Push out what was written before announcing it: without the fflush a
		// reader would go looking on the card for bytes still sitting in the
		// stdio buffer.
		fflush(d->f);
		d->done += n;
		growfile_progress(d->path, d->done);
	}
	return true;
}

// --- the DASH shape --------------------------------------------------------

// One segment: request, unwrap, write. `count` of them, or to the end when
// count is 0.
static bool open_output(download_t *d);

static bool dash_segment_url(const void *stream, int index, char *out, size_t size) {
	return tidal_dash_segment_url(stream, index, out, size);
}

static bool dash_open_output(void *opaque) { return open_output(opaque); }

static void dash_set_error_key(const char *key) { set_error(tr(key)); }

static void dash_slow_start(int seconds) { streamcache_fetch_slow_start(&fetch, seconds); }

static void dash_context(streamcache_dash_t *ctx, download_t *d, char *out, size_t size) {
	*ctx = (streamcache_dash_t){
		.label = "tidalcache",
		.cannot_reach_key = "tidal_cannot_reach_tidal",
		.format_key = "tidal_format_unsupported",
		.init_url = d->stream.init_url,
		.codecs = d->stream.codecs,
		.start_number = d->stream.start_number,
		.segment_count = d->stream.segment_count,
		.generation = d->generation,
		.current_generation = current_generation,
		.stream = &d->stream,
		.segment_url = dash_segment_url,
		.open_output = dash_open_output,
		.unwrap = &d->unwrap,
		.f = &d->f,
		.done = &d->done,
		.next_segment = &d->next_segment,
		.path = d->path,
		.set_error_raw = set_error,
		.set_error_key = dash_set_error_key,
		.prune = prune,
		.slow_start = dash_slow_start,
		.opaque = d,
		.out = out,
		.out_size = size,
	};
}

static bool pump_dash(download_t *d, int count, bool *finished) {
	streamcache_dash_t ctx;
	dash_context(&ctx, d, NULL, 0);
	return streamcache_dash_pump(&ctx, count, finished);
}

static void *download_thread(void *arg) {
	// In the background like every other worker: there is only one core, and a
	// thread writing to the card at full priority takes it from the interface.
	thread_be_background("tidal download");

	download_t *d = arg;
	bool finished = false;
	bool ok = d->stream.kind == TIDAL_STREAM_DASH ? pump_dash(d, 0, &finished) : pump_file(d, 0, &finished);
	download_end(d, ok && finished);
	return NULL;
}

// --- starting a download ---------------------------------------------------

// What both shapes have in common: the marker and the output file.
static bool open_output(download_t *d) {
	int err = streamcache_fetch_open_output(&d->f, d->path, d->marker, "tidalcache");
	if (err) {
		set_error(err == ENOSPC ? tr("card_full") : tr("card_write_failed"));
		return false;
	}
	return true;
}

// The two start_* functions have a precise contract with their caller, spelled
// out because getting it wrong here is a use-after-free.
//
// `*consumed` comes out true when download_end() has already run: the track
// finished during prebuffering, or it failed after the file was open. In both
// cases `d` no longer exists, and the caller must not touch it nor release the
// turn (download_end already did).
//
// False means `d` is still alive: either it went well and the rest downloads
// on a thread, or it failed before opening anything and must be freed by hand.
static bool start_dash(download_t *d, bool *consumed, char *out, size_t size) {
	streamcache_dash_t ctx;
	dash_context(&ctx, d, out, size);
	switch (streamcache_dash_start(&ctx)) {
	case STREAMCACHE_DASH_PUMP_FAILED:
		download_end(d, false);
		*consumed = true;
		out[0] = '\0';
		return false;
	case STREAMCACHE_DASH_COMPLETE:
		download_end(d, true); // short track: it is all here already
		*consumed = true;
		return true;
	case STREAMCACHE_DASH_RUNNING:
		return true;
	case STREAMCACHE_DASH_OPEN_FAILED:
	default:
		return false;
	}
}

static bool start_file(download_t *d, bool *consumed, int duration_secs, char *out, size_t size) {
	if (!http_stream_open(&d->http, d->stream.url, FETCH_TIMEOUT_SECS)) {
		const char *why = http_last_error();
		fprintf(stderr, "tidalcache: %ld does not open%s%s\n", d->track_id, why && why[0] ? ": " : "",
				why && why[0] ? why : "");
		set_error(why && why[0] ? why : tr("tidal_cannot_reach_tidal"));
		return false;
	}
	d->http_open = true;
	d->total = d->http.content_length;
	prune(d->total > 0 ? d->total : 0);

	if (!open_output(d)) {
		return false;
	}

	streamcache_fetch_publish_stream(&fetch, &d->http, d->track_id);

	growfile_announce(d->path, d->total);

	// The prebuffer, identical to Qobuz's: a first chunk is downloaded against
	// the clock, which gives the network's speed, and from that how much must
	// be in hand for playback not to catch up with the download. The reasoning
	// in full is in qobuzcache.c and qobuzcache.h: same formula, same numbers,
	// and a change has to be made in both places.
	long want = STREAM_PREBUFFER;
	if (d->total > 0 && d->total < want) {
		want = d->total;
	}

	long probe = want < STREAM_PROBE ? want : STREAM_PROBE;
	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);

	bool finished = false;
	if (!pump_file(d, probe, &finished)) {
		set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		*consumed = true;
		out[0] = '\0';
		return false;
	}

	if (!finished && d->total > 0 && duration_secs > 0) {
		struct timespec t1;
		clock_gettime(CLOCK_MONOTONIC, &t1);
		double elapsed = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;

		double measured = elapsed > 0.3 ? d->done / elapsed : 0.0;
		double required = (double)d->total / duration_secs;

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
			double head = (double)d->total * (1.0 - measured / (required * 1.2));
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
			printf("tidalcache: %ld needs %.0f KB/s, the network gives %.0f -> starting with %ld KB of %ld\n", d->track_id,
				   required / 1024, measured / 1024, want / 1024, d->total / 1024);

			int wait_secs = (int)((want - d->done) / measured);
			if (wait_secs >= 2) {
				streamcache_fetch_slow_start(&fetch, wait_secs);
			}
		}
	}

	if (!finished && d->done < want && !pump_file(d, want, &finished)) {
		set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		*consumed = true;
		out[0] = '\0';
		return false;
	}

	snprintf(out, size, "%.500s", d->path);

	if (finished) {
		download_end(d, true); // short track: it is all here already
		*consumed = true;
	}
	return true;
}

bool tidalcache_start(long track_id, const tidal_stream_t *stream, int duration_secs, char *out, size_t size) {
	if (!out || size == 0) {
		return false;
	}
	out[0] = '\0';
	set_error("");

	if (!tidalcache_ready()) {
		fprintf(stderr, "tidalcache: no card to write to\n");
		set_error(tr("download_no_card"));
		return false;
	}
	if (!stream) {
		set_error(tr("tidal_no_track_address"));
		return false;
	}
	if (stream->kind == TIDAL_STREAM_FILE && !stream->url[0]) {
		set_error(tr("tidal_no_track_address"));
		return false;
	}
	if (stream->kind == TIDAL_STREAM_DASH && (!stream->init_url[0] || stream->segment_count <= 0)) {
		set_error(tr("tidal_manifest_incomplete"));
		return false;
	}

	const char *ext = tidalcache_extension(stream);

	char path[512];
	path_with_ext(track_id, ext, path, sizeof(path));

	// Already downloaded in full: no network, no wait.
	if (have_file(path, out, size)) {
		return true;
	}

	if (!ensure_dir()) {
		set_error(tr("cache_folder_failed"));
		return false;
	}

	// This track is already downloading, and it is the one being listened to.
	// Starting over would mean reopening the file for writing -- truncating it
	// -- under the nose of the decoder reading it.
	if (growfile_is_growing(path)) {
		snprintf(out, size, "%.500s", path);
		return true;
	}

	download_t *d = calloc(1, sizeof(*d));
	if (!d) {
		set_error(tr("out_of_memory"));
		return false;
	}
	d->track_id = track_id;
	d->stream = *stream;
	snprintf(d->path, sizeof(d->path), "%s", path);
	marker_path(d->path, d->marker, sizeof(d->marker));

	// One at a time, and the turn is shared with Qobuz: there is only one
	// network.
	//
	// The download in progress is not abandoned from here: this function is
	// also called by the prefetch, and abandoning would cut off the track
	// being listened to in order to get ahead with the next one. Abandoning is
	// done by whoever received a user command -- the page, via
	// streamturn_abandon_all().
	streamcache_fetch_acquire();

	// The generation is taken AFTER the wait: a value read before it would be
	// stale by the time the turn arrives, and a track change that happened
	// during the wait would cancel this download the moment it starts.
	d->generation = current_generation();

	streamcache_fetch_publish_id(&fetch, track_id);

	bool consumed = false;
	bool started = d->stream.kind == TIDAL_STREAM_DASH ? start_dash(d, &consumed, out, size)
													   : start_file(d, &consumed, duration_secs, out, size);

	// From here on `d` may be touched only while consumed is false: when true,
	// download_end() has already freed it, turn included.
	if (consumed) {
		return started;
	}

	if (!started) {
		// Failed before opening anything: nothing to close here except the
		// turn, which download_end never got the chance to release.
		if (d->http_open) {
			http_stream_close(&d->http);
		}
		streamcache_fetch_release(&fetch, &d->http, track_id);
		streamcache_fetch_release_turn();
		free(d);
		return false;
	}

	// Both values are read before the thread starts: from that moment `d`
	// belongs to the thread, and a short file can download in full and free it
	// before any line below could read it.
	long started_done = d->done;
	bool started_dash = d->stream.kind == TIDAL_STREAM_DASH;

	pthread_t thread;
	if (pthread_create(&thread, NULL, download_thread, d) != 0) {
		set_error(tr("cannot_start_the_download"));
		download_end(d, false); // releases the turn as well
		out[0] = '\0';
		return false;
	}
	pthread_detach(thread);

	printf("tidalcache: %ld starts at %ld KB%s\n", track_id, started_done / 1024,
		   started_dash ? " (segments)" : "");
	return true;
}
