#ifndef YTMCACHE_INTERNAL_H
#define YTMCACHE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "src/system/library/mp4adts.h"
#include "src/system/library/mp4flac.h"
#include "src/system/library/webmogg.h"
#include "src/system/net/http.h"
#include "src/system/streaming/ytm.h"

// The download record shared by ytmcache.c and its file-download module. It is
// private to the cache: the page only ever sees paths.

typedef struct {
	long track_id;
	char path[512];
	char marker[544];
	FILE *f;
	long done;  // bytes written to the file (the remuxed output on FILE)
	long total; // bytes expected, 0 when unknown
	unsigned generation;

	ytm_stream_t stream;

	// FILE
	//
	// Downloaded in bounded Range chunks and remuxed as it arrives, so playback
	// can start from a prebuffer. `input_done` counts the bytes taken off the
	// network and `done` the bytes written to the card: they differ for AAC and
	// Opus, whose remux changes the size. `file_mode` says which remuxer is
	// running; 2 is the ordinary-MP4 fallback, written raw.
	int file_mode; // 0 = fMP4->ADTS, 1 = WebM->Ogg, 2 = raw .m4a
	mp4adts_stream_t *adts;
	webmogg_stream_t *webm;
	long input_done;
	long input_total;
	bool fallback_m4a; // the stream turned out not to be fragmented
	http_stream_t http;
	bool http_open;

	// DASH
	mp4flac_t unwrap;
	int next_segment; // the next one to request, in YouTube Music's numbering
} download_t;

void ytmcache_set_error(const char *what);
unsigned ytmcache_current_generation(void);
void ytmcache_cancel_range(void);
long ytmcache_prebuffer_target(const download_t *d, int duration_secs);
bool ytmcache_pump_file(download_t *d, long until, bool *finished);

#endif /* YTMCACHE_INTERNAL_H */
