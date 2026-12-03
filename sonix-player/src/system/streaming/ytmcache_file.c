#include "ytmcache_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/lang.h"
#include "src/system/decode/growfile.h"

// The FILE shape of the YouTube Music cache: one track as a single ranged URL,
// downloaded a chunk at a time and unwrapped into the cache file as it arrives.
// The buffer is the chunk plus whatever a remuxer needs to finish one fragment:
// never the whole song, which is what used to hold playback back until the last
// byte landed.

// Small enough that the first fragment arrives quickly, large enough that a
// song's dozens of fragments cost a handful of requests rather than hundreds.
#define YTM_RANGE_CHUNK (512L * 1024L)

// A few seconds of music in hand before the decoder is allowed to start, and a
// floor so a slow network's first hiccup does not stop playback right after it
// starts. The seconds figure is turned into bytes from the track's own size and
// duration, because half a megabyte is twelve seconds of one track and four of
// another.
#define YTM_STREAM_HEAD_SECS 12
#define YTM_STREAM_HEAD_BYTES (256L * 1024L)

// A remuxer that has taken this much input and still produced nothing is not
// going to: refuse it rather than let the bounded buffer grow into the song.
#define YTM_STREAM_GUARD_BYTES (16L * 1024L * 1024L)

#define YTM_FETCH_TIMEOUT_SECS 20

// One Range request. The response must lie inside the range asked for: a
// server that answers with the whole file, or with a shifted range, would leave
// a gap or a double in the middle of the track.
static bool fetch_range(download_t *d, long from, long to, char **piece, size_t *piece_len) {
	char headers[400];
	snprintf(headers, sizeof(headers), "%s%s%sRange: bytes=%ld-%ld\r\n", d->stream.user_agent[0] ? "User-Agent: " : "",
			 d->stream.user_agent, d->stream.user_agent[0] ? "\r\n" : "", from, to);
	http_req_t req = {0};
	req.extra_headers = headers;
	req.allow_empty_body = true; // so a 206 counts as the success it is
	int status = 0;
	bool ok = http_request(d->stream.url, &req, piece, piece_len, (size_t)(to - from + 1) + 1024,
						   YTM_FETCH_TIMEOUT_SECS * 2, &status);
	if (!ok || !*piece || (status != 206 && status != 200) || *piece_len == 0 ||
		(long)*piece_len > to - from + 1) {
		const char *why = http_last_error();
		fprintf(stderr, "ytmcache: %ld range %ld-%ld failed (HTTP %d, %zu bytes)%s%s\n", d->track_id, from, to, status,
				*piece_len, why && why[0] ? ": " : "", why && why[0] ? why : "");
		ytmcache_set_error(why && why[0] ? why : tr("ytm_cannot_reach_ytm"));
		free(*piece);
		*piece = NULL;
		return false;
	}
	return true;
}

// How much output to have before the decoder may start. Fixed floor, raised to
// a dozen seconds of this track when its size and duration are known.
long ytmcache_prebuffer_target(const download_t *d, int duration_secs) {
	long want = YTM_STREAM_HEAD_BYTES;
	if (d->input_total > 0 && duration_secs > 0) {
		long per_sec = d->input_total / duration_secs;
		long floor_bytes = per_sec * YTM_STREAM_HEAD_SECS;
		if (floor_bytes > want) {
			want = floor_bytes;
		}
	}
	if (d->input_total > 0 && want > d->input_total) {
		want = d->input_total;
	}
	return want;
}

// Downloads until `until` bytes of OUTPUT are on the card (or the whole track,
// with until == 0), feeding each chunk to the remuxer. `*finished` is set when
// the last input byte arrived.
bool ytmcache_pump_file(download_t *d, long until, bool *finished) {
	*finished = false;

	if (d->input_total <= 0) {
		ytmcache_set_error(tr("ytm_no_track_address"));
		return false;
	}

	for (;;) {
		if (until != 0 && d->done >= until) {
			return true; // prebuffered enough: the rest may continue elsewhere
		}
		if (d->input_done >= d->input_total) {
			*finished = true;
			return true;
		}
		if (ytmcache_current_generation() != d->generation) {
			return false; // something else is playing now
		}

		long from = d->input_done;
		long to = from + YTM_RANGE_CHUNK - 1;
		if (to >= d->input_total) {
			to = d->input_total - 1;
		}

		char *piece = NULL;
		size_t piece_len = 0;
		if (!fetch_range(d, from, to, &piece, &piece_len)) {
			return false;
		}

		if (d->file_mode == 0) {
			mp4adts_result_t r = mp4adts_stream_feed(d->adts, (const uint8_t *)piece, piece_len);
			free(piece);
			if (r == MP4ADTS_NOT_FRAGMENTED) {
				d->fallback_m4a = true;
				return false;
			}
			if (r != MP4ADTS_OK) {
				ytmcache_set_error(r == MP4ADTS_WRITE_FAILED ? tr("card_write_failed") : tr("ytm_format_unsupported"));
				return false;
			}
		} else if (d->file_mode == 1) {
			webmogg_result_t r = webmogg_stream_feed(d->webm, (const uint8_t *)piece, piece_len);
			free(piece);
			if (r != WEBMOGG_OK) {
				ytmcache_set_error(r == WEBMOGG_WRITE_FAILED ? tr("card_write_failed") : tr("ytm_format_unsupported"));
				return false;
			}
		} else {
			// Ordinary MP4 fallback: the bytes are the file.
			if (fwrite(piece, 1, piece_len, d->f) != piece_len) {
				fprintf(stderr, "ytmcache: write failed (card full?)\n");
				free(piece);
				return false;
			}
			free(piece);
		}

		d->input_done += (long)piece_len;

		// Push out what was written before announcing it: without the fflush a
		// reader would go looking on the card for bytes still sitting in the
		// stdio buffer.
		fflush(d->f);
		d->done = ftell(d->f);
		growfile_progress(d->path, d->done);

		if (d->done == 0 && d->input_done > YTM_STREAM_GUARD_BYTES) {
			fprintf(stderr, "ytmcache: %ld took %ld KB with no audio produced\n", d->track_id, d->input_done / 1024);
			ytmcache_set_error(tr("ytm_format_unsupported"));
			return false;
		}
	}
}
