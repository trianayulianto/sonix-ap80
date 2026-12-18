#include "ytmcache.h"

#include "streamcache_dash.h"
#include "streamcache_fetch.h"
#include "streamcache_store.h"
#include "ytmcache_internal.h"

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
#include "src/system/library/mp4adts.h"
#include "src/system/library/webmogg.h"
#include "src/system/streaming/streamturn.h"
#include "src/system/core/utils.h"
#include "src/system/core/lang.h"

#define FETCH_TIMEOUT_SECS 20
#define FETCH_CHUNK 32768

// A DASH segment is a few hundred kilobytes -- four seconds of audio -- and is
// fetched into memory whole before being unwrapped. The ceiling is deliberately
// generous: it only stops a runaway response from taking all the RAM there is.
#define SEGMENT_LIMIT (8 * 1024 * 1024)

// How many segments are fetched before playback starts. Each is worth about
// four seconds, so three put roughly a dozen seconds in hand: the same order of
// magnitude as the Qobuz prebuffer, arrived at by a different route.
#define DASH_HEAD_SEGMENTS 3

static streamcache_store_t store =
	STREAMCACHE_STORE_INIT("ytmcache", "ytm-art", YTMCACHE_MAX_BYTES, YTMCACHE_CLEAR_EVERY);
#define cache_dir store.dir

// The length the API gave for a track, kept for the now-playing bar while the
// file is still being written. A growing file has no length the decoder can
// report -- its end is not on the card yet -- so without this the whole song
// reads as 0:00 until the last byte lands, which is exactly the stretch the
// listener is going through. A handful of slots is enough: only the track
// playing and the one or two prefetched ahead of it are ever asked about.
#define YTMCACHE_DURATIONS 8
static struct {
	long id;
	int secs;
} durations[YTMCACHE_DURATIONS];
static int durations_next;
static pthread_mutex_t durations_lock = PTHREAD_MUTEX_INITIALIZER;

static void durations_set(long id, int secs) {
	if (id <= 0 || secs <= 0) {
		return;
	}
	pthread_mutex_lock(&durations_lock);
	for (int i = 0; i < YTMCACHE_DURATIONS; i++) {
		if (durations[i].id == id) {
			durations[i].secs = secs;
			pthread_mutex_unlock(&durations_lock);
			return;
		}
	}
	durations[durations_next].id = id;
	durations[durations_next].secs = secs;
	durations_next = (durations_next + 1) % YTMCACHE_DURATIONS;
	pthread_mutex_unlock(&durations_lock);
}

int ytmcache_duration_secs(const char *path) {
	long id = ytmcache_track_id(path);
	if (id <= 0) {
		return 0;
	}
	int secs = 0;
	pthread_mutex_lock(&durations_lock);
	for (int i = 0; i < YTMCACHE_DURATIONS; i++) {
		if (durations[i].id == id) {
			secs = durations[i].secs;
			break;
		}
	}
	pthread_mutex_unlock(&durations_lock);
	return secs;
}

static __thread char last_error[192];

const char *ytmcache_last_error(void) { return last_error; }

void ytmcache_set_error(const char *what) { snprintf(last_error, sizeof(last_error), "%s", what ? what : ""); }

void ytmcache_abandon_all(void);

static void register_abandon_once(void) {
	static bool done;
	if (!done) {
		done = true;
		streamturn_register_abandon(ytmcache_abandon_all);
	}
}

void ytmcache_set_root(const char *sd_root) {
	register_abandon_once();
	streamcache_store_set_root(&store, sd_root, YTMCACHE_DIR);
}

bool ytmcache_ready(void) { return streamcache_store_ready(&store); }

static const char *extension_for(const char *mime) {
	if (!mime || !*mime) {
		return "aac";
	}
	if (strstr(mime, "mpeg") || strstr(mime, "mp3")) {
		return "mp3";
	}
	if (strstr(mime, "opus")) {
		return "opus"; // the WebM rewritten as Ogg Opus, see start_file()
	}
	if (strstr(mime, "flac")) {
		return "flac";
	}
	if (strstr(mime, "aac")) {
		return "aac"; // the fragmented MP4 rewritten as ADTS, see start_file()
	}
	if (strstr(mime, "mp4") || strstr(mime, "m4a")) {
		return "m4a";
	}
	return "aac";
}

// YouTube Music differs from Qobuz: a DASH manifest declares mimeType
// "audio/mp4" even when FLAC is inside, because MP4 is only the wrapper. After
// mp4flac the wrapper is gone and the file is a .flac for all purposes --
// calling it .m4a would hand it to the wrong decoder.
const char *ytmcache_extension(const ytm_stream_t *stream) {
	if (!stream) {
		return "flac";
	}
	if (stream->kind == YTM_STREAM_DASH) {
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

void ytmcache_path(long track_id, const char *mime, char *out, size_t size) {
	path_with_ext(track_id, extension_for(mime), out, size);
}

static void marker_path(const char *path, char *out, size_t size) {
	streamcache_store_marker_path(path, out, size);
}

static bool have_file(const char *path, char *out, size_t size) {
	return streamcache_store_have_file(path, out, size);
}

bool ytmcache_incomplete(const char *path) {
	return ytmcache_owns(path) && !have_file(path, NULL, 0);
}

bool ytmcache_has(long track_id, const char *mime, char *out, size_t size) {
	char path[512];
	ytmcache_path(track_id, mime, path, sizeof(path));
	if (!path[0]) {
		return false;
	}
	return have_file(path, out, size);
}

bool ytmcache_find(long track_id, char *out, size_t size) {
	if (!ytmcache_ready()) {
		if (out && size) {
			out[0] = '\0';
		}
		return false;
	}
	static const char *const EXTS[] = {"opus", "aac", "m4a"};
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

long ytmcache_bytes(void) { return (long)streamcache_store_bytes(&store); }

static void prune(long keep_room_for) { streamcache_store_prune(&store, keep_room_for); }

void ytmcache_set_protected(const char *const *paths, int count) {
	streamcache_store_set_protected(&store, paths, count);
}

void ytmcache_clear(void) { streamcache_store_clear(&store, false); }

void ytmcache_note_played(const char *path) { streamcache_store_note_played(&store, path); }

void ytmcache_clear_on_exit(void) { streamcache_store_clear_on_exit(&store); }

static bool read_tag(const char *path, const char *key, char *out, size_t size) {
	return streamcache_store_read_tag(path, key, out, size);
}

const char *ytmcache_dir(void) { return streamcache_store_dir(&store); }

bool ytmcache_owns(const char *path) { return streamcache_store_owns(&store, path); }

bool ytmcache_album_id(const char *path, char *out, size_t size) {
	if (!ytmcache_owns(path)) {
		if (out && size) {
			out[0] = '\0';
		}
		return false;
	}
	return read_tag(path, "album_id", out, size);
}

long ytmcache_track_id(const char *path) {
	if (!ytmcache_owns(path)) {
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



static streamcache_fetch_t fetch = STREAMCACHE_FETCH_INIT("ytmcache", "ytm download");

void ytmcache_set_slow_start_cb(void (*cb)(int seconds)) { streamcache_fetch_set_slow_start_cb(&fetch, cb); }

void ytmcache_wait_idle(void) { streamcache_fetch_wait_idle(); }

long ytmcache_downloading_id(void) { return (long)streamcache_fetch_active_id(&fetch); }

bool ytmcache_downloading_path(char *out, size_t size) { return streamcache_fetch_active_path(&fetch, out, size); }

void ytmcache_set_network_wanted(bool wanted) { streamcache_fetch_set_network_wanted(&fetch, wanted); }
bool ytmcache_network_wanted(void) { return streamcache_fetch_network_wanted(&fetch); }

void ytmcache_abandon_all(void) {
	streamcache_fetch_abandon_all(&fetch);
	ytmcache_cancel_range();
}

static unsigned current_generation(void) { return streamcache_fetch_generation(&fetch); }

unsigned ytmcache_current_generation(void) { return current_generation(); }

static void download_end(download_t *d, bool ok) {
	// The stream is about to die: take it out of sight of anything that might
	// tug it first, and only then close it.
	streamcache_fetch_release(&fetch, &d->http, d->track_id);

	// The remuxer first: an Ogg stream needs its last page written, with the
	// end-of-stream flag, before the file is closed. On a failed download the
	// page is still flushed, but the marker below is what keeps it out of the
	// cache, so a half-written stream is never mistaken for a finished one.
	if (d->webm) {
		webmogg_result_t wr = webmogg_stream_end(d->webm);
		d->webm = NULL;
		if (ok && wr != WEBMOGG_OK) {
			ok = false;
		}
	}
	if (d->adts) {
		mp4adts_stream_end(d->adts);
		d->adts = NULL;
	}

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

	// FILE: what must add up is the INPUT from the network, not the remuxed
	// output, whose size is not the track's content length.
	if (ok && d->stream.kind == YTM_STREAM_FILE && d->input_total > 0 && d->input_done != d->input_total) {
		fprintf(stderr, "ytmcache: %ld cut short at %ld of %ld input bytes\n", d->track_id, d->input_done,
				d->input_total);
		ok = false;
	}
	// On DASH the file starts with a locally written header, so it is never
	// empty even when not one sample arrived. The right comparison is against
	// that header: a file still exactly its length got no music, and marking
	// it complete would keep a silent track in the cache forever, never
	// downloaded again.
	if (ok && d->stream.kind == YTM_STREAM_DASH && d->done <= d->unwrap.header_bytes) {
		fprintf(stderr, "ytmcache: %ld brought no samples\n", d->track_id);
		ok = false;
	}
	if (ok && d->done == 0) {
		ok = false;
	}

	// Publish completion before waking a decoder waiting at EOF. It checks
	// this exact file, not another cached format of the same track.
	if (ok && remove(d->marker) != 0) {
		ok = false;
	}
	growfile_finish(d->path, ok);
	if (ok) {
		printf("ytmcache: %ld complete (%ld KB)\n", d->track_id, d->done / 1024);
	} else {
		// The marker is left in place: next time round the track counts as
		// incomplete and is downloaded again instead of playing half of it.
		printf("ytmcache: %ld not completed\n", d->track_id);
	}

	// The turn is released last, not as soon as the stream is closed: while
	// the marker is still there the track counts as incomplete, and whoever
	// was waiting for the turn would start downloading what has just finished
	// downloading.
	streamturn_release();

	free(d);
}

// --- the DASH shape --------------------------------------------------------

// One segment: request, unwrap, write. `count` of them, or to the end when
// count is 0.
static bool open_output(download_t *d);

static bool dash_segment_url(const void *stream, int index, char *out, size_t size) {
	return ytm_dash_segment_url(stream, index, out, size);
}

static bool dash_open_output(void *opaque) { return open_output(opaque); }

static void dash_set_error_key(const char *key) { ytmcache_set_error(tr(key)); }

static void dash_slow_start(int seconds) { streamcache_fetch_slow_start(&fetch, seconds); }

static void dash_context(streamcache_dash_t *ctx, download_t *d, char *out, size_t size) {
	*ctx = (streamcache_dash_t){
		.label = "ytmcache",
		.cannot_reach_key = "ytm_cannot_reach_ytm",
		.format_key = "ytm_format_unsupported",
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
		.set_error_raw = ytmcache_set_error,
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
	thread_be_background("ytm download");

	download_t *d = arg;
	bool finished = false;
	bool ok = d->stream.kind == YTM_STREAM_DASH ? pump_dash(d, 0, &finished) : ytmcache_pump_file(d, 0, &finished);
	download_end(d, ok && finished);
	return NULL;
}

// --- starting a download ---------------------------------------------------

// What both shapes have in common: the marker and the output file.
static bool open_output(download_t *d) {
	// The marker before the file: if power is lost between the two lines, an
	// orphan marker (which does nothing) is better than an incomplete file
	// that looks good.
	FILE *marker = fopen(d->marker, "wb");
	if (!marker || fclose(marker) != 0) {
		ytmcache_set_error(errno == ENOSPC ? tr("card_full") : tr("card_write_failed"));
		return false;
	}

	d->f = fopen(d->path, "wb");
	if (!d->f) {
		fprintf(stderr, "ytmcache: %s does not open for writing: %s\n", d->path, strerror(errno));
		ytmcache_set_error(errno == ENOSPC ? tr("card_full") : tr("card_write_failed"));
		return false;
	}
	// The file this track is really being written to. Set here and not at the
	// request, because the fallback download reopens under another name and the
	// queue must be able to find whichever one is live.
	streamcache_fetch_publish_path(&fetch, d->path);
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

// YouTube Music: one URL for the whole track, downloaded in bounded Range
// chunks and remuxed as it arrives (mp4adts.h / webmogg.h), so playback starts
// from a prebuffer instead of after the last byte. The rest of the download
// continues on a worker thread, exactly as the Qobuz path does.
#define YTM_FILE_LIMIT (80L * 1024L * 1024L)

// The ordinary-MP4 fallback: the file is kept exactly as it came. It is rare
// enough (itag 140 and 251 are always fragmented or WebM) that it need not
// stream; a second, plain download is simpler than teaching the fragment
// reader to hold back a whole file it cannot unwrap.
static bool file_raw_m4a(download_t *d, char *out, size_t size, bool *consumed) {
	d->file_mode = 2;
	d->input_done = 0;
	d->done = 0;
	d->fallback_m4a = false;

	path_with_ext(d->track_id, "m4a", d->path, sizeof(d->path));
	marker_path(d->path, d->marker, sizeof(d->marker));
	if (!open_output(d)) {
		return false;
	}
	// Raw: the output is exactly the input, so its length is known.
	growfile_announce(d->path, d->input_total);

	bool finished = false;
	if (!ytmcache_pump_file(d, 0, &finished) || !finished) {
		ytmcache_set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		*consumed = true;
		out[0] = '\0';
		return false;
	}

	snprintf(out, size, "%.500s", d->path);
	download_end(d, true);
	*consumed = true;
	return true;
}

static bool start_file(download_t *d, bool *consumed, int duration_secs, char *out, size_t size) {
	long total = d->stream.content_length;
	if (total <= 0 || total > YTM_FILE_LIMIT) {
		ytmcache_set_error(total > YTM_FILE_LIMIT ? tr("download_failed") : tr("ytm_no_track_address"));
		return false;
	}
	d->input_total = total;
	d->input_done = 0;
	d->done = 0;

	// Opus arrives as WebM, rewritten as Ogg; everything else as a fragmented
	// MP4, rewritten as ADTS.
	d->file_mode = strstr(d->stream.mime, "opus") != NULL ? 1 : 0;

	// Make room for the whole track before starting: the remuxed output is
	// close enough to the content length that an eighth of it is comfortable.
	prune(total + total / 8);

	if (!open_output(d)) {
		return false;
	}
	// A close estimate of the final size: the remux keeps the audio bytes and
	// adds only framing, so the content length is within a percent or two. It
	// is what growfile_span needs to know this file is still growing.
	growfile_announce(d->path, total);

	if (d->file_mode == 1) {
		d->webm = webmogg_stream_begin(d->f);
		if (!d->webm) {
			ytmcache_set_error(tr("out_of_memory"));
			download_end(d, false);
			*consumed = true;
			out[0] = '\0';
			return false;
		}
	} else {
		d->adts = mp4adts_stream_begin(d->f);
		if (!d->adts) {
			ytmcache_set_error(tr("out_of_memory"));
			download_end(d, false);
			*consumed = true;
			out[0] = '\0';
			return false;
		}
	}

	bool finished = false;
	if (!ytmcache_pump_file(d, ytmcache_prebuffer_target(d, duration_secs), &finished)) {
		if (d->fallback_m4a) {
			// Not fragmented after all: discard the ADTS half and keep the
			// file as the plain .m4a it is.
			char old_path[512];
			snprintf(old_path, sizeof(old_path), "%s", d->path);
			char old_marker[544];
			snprintf(old_marker, sizeof(old_marker), "%s", d->marker);
			if (d->adts) {
				mp4adts_stream_end(d->adts);
				d->adts = NULL;
			}
			if (d->f) {
				fclose(d->f);
				d->f = NULL;
			}
			remove(old_path);
			remove(old_marker);
			growfile_finish(old_path, false);
			return file_raw_m4a(d, out, size, consumed);
		}
		ytmcache_set_error(current_generation() != d->generation ? tr("download_cancelled") : tr("download_interrupted"));
		download_end(d, false);
		*consumed = true;
		out[0] = '\0';
		return false;
	}

	if (finished) {
		// Short track: the prebuffer was the whole thing.
		snprintf(out, size, "%.500s", d->path);
		download_end(d, true);
		*consumed = true;
		return true;
	}

	// The prebuffer is on the card: hand the path back so the decoder starts,
	// and let the download continue on its thread.
	snprintf(out, size, "%.500s", d->path);
	*consumed = false;
	return true;
}

bool ytmcache_start(long track_id, const ytm_stream_t *stream, int duration_secs, char *out, size_t size) {
	if (!out || size == 0) {
		return false;
	}
	out[0] = '\0';
	ytmcache_set_error("");

	if (!ytmcache_ready()) {
		fprintf(stderr, "ytmcache: no card to write to\n");
		ytmcache_set_error(tr("download_no_card"));
		return false;
	}
	if (!stream) {
		ytmcache_set_error(tr("ytm_no_track_address"));
		return false;
	}
	if (stream->kind == YTM_STREAM_FILE && !stream->url[0]) {
		ytmcache_set_error(tr("ytm_no_track_address"));
		return false;
	}
	if (stream->kind == YTM_STREAM_DASH && (!stream->init_url[0] || stream->segment_count <= 0)) {
		ytmcache_set_error(tr("ytm_manifest_incomplete"));
		return false;
	}

	// Kept for the now-playing bar before the file is complete: the decoder
	// cannot know the length of a file whose end has not been written.
	durations_set(track_id, duration_secs);

	const char *ext = ytmcache_extension(stream);

	char path[512];
	path_with_ext(track_id, ext, path, sizeof(path));

	// Already downloaded in full: no network, no wait.
	if (have_file(path, out, size)) {
		return true;
	}

	if (!ensure_dir()) {
		ytmcache_set_error(tr("cache_folder_failed"));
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
		ytmcache_set_error(tr("out_of_memory"));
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

	// The previous holder may have finished this very file during the wait.
	if (have_file(path, out, size)) {
		streamcache_fetch_release_turn();
		free(d);
		return true;
	}

	// The generation is taken AFTER the wait: a value read before it would be
	// stale by the time the turn arrives, and a track change that happened
	// during the wait would cancel this download the moment it starts.
	d->generation = current_generation();

	streamcache_fetch_publish_id(&fetch, track_id);

	bool consumed = false;
	bool started = d->stream.kind == YTM_STREAM_DASH ? start_dash(d, &consumed, out, size)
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
	bool started_dash = d->stream.kind == YTM_STREAM_DASH;

	pthread_t thread;
	if (pthread_create(&thread, NULL, download_thread, d) != 0) {
		ytmcache_set_error(tr("cannot_start_the_download"));
		download_end(d, false); // releases the turn as well
		out[0] = '\0';
		return false;
	}
	pthread_detach(thread);

	printf("ytmcache: %ld starts at %ld KB%s\n", track_id, started_done / 1024,
		   started_dash ? " (segments)" : "");
	return true;
}
