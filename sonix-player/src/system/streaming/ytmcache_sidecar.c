#include "ytmcache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "src/system/net/http.h"
#include "src/system/streaming/ytm.h"
#include "streamcache_store.h"

// The .tags sidecar and the cover beside a cached YouTube Music track: what the
// API knows and the audio file does not.

#define FETCH_TIMEOUT_SECS 20

void ytmcache_write_sidecars(long track_id, const char *mime, const char *title, const char *artist,
							   const char *album, const char *album_id, int track_number, const char *cover_url) {
	if (!ytmcache_ready()) {
		return;
	}

	// The real file, not the one the MIME type would suggest.
	//
	// For a hi-res track the two differ: the DASH manifest declares
	// "audio/mp4" (the wrapper), but after mp4flac the wrapper is gone and the
	// file on the card is named .flac. Trusting the MIME type would put the
	// tags in "<id>.m4a.tags", which nothing reads.
	char path[512];
	if (!ytmcache_find(track_id, path, sizeof(path))) {
		ytmcache_path(track_id, mime, path, sizeof(path));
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
		fprintf(f, "cover_px=%d\n", ytm_cover_px());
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
	// changing `[ytm] cover_size` also applies to tracks already cached.
	char cover[544];
	const char *dot = strrchr(path, '.');
	snprintf(cover, sizeof(cover), "%.*s.jpg", dot ? (int)(dot - path) : (int)strlen(path), path);

	int want_px = ytm_cover_px();
	char had[16] = "";
	bool same_size = streamcache_store_read_tag(path, "cover_px", had, sizeof(had)) && atoi(had) == want_px;

	struct stat st;
	if (same_size && stat(cover, &st) == 0 && st.st_size > 0) {
		return; // already fetched, and at this size
	}

	char *body = NULL;
	size_t len = 0;
	if (!http_get(cover_url, &body, &len, 4 * 1024 * 1024, FETCH_TIMEOUT_SECS) || !body) {
		const char *why = http_last_error();
		fprintf(stderr, "ytmcache: cover '%s' not downloaded: %s\n", cover_url,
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
