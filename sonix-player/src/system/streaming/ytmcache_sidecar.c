#include "ytmcache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "src/system/core/md5.h"
#include "src/system/net/http.h"
#include "src/system/streaming/ytm.h"
#include "streamcache_store.h"

// The .tags sidecar and the cover beside a cached YouTube Music track: what the
// API knows and the audio file does not.

#define FETCH_TIMEOUT_SECS 20

static bool fetch_cover(const char *url, const char *cover) {
	char *body = NULL;
	size_t len = 0;
	if (!http_get(url, &body, &len, 4 * 1024 * 1024, FETCH_TIMEOUT_SECS) || !body || !len) {
		const char *why = http_last_error();
		fprintf(stderr, "ytmcache: cover not downloaded: %s\n", why && why[0] ? why : "empty response");
		free(body);
		return false;
	}

	// Now Playing may still be reading the old image during the download.
	char tmp[560];
	snprintf(tmp, sizeof(tmp), "%s.tmp", cover);
	FILE *img = fopen(tmp, "wb");
	if (!img) {
		free(body);
		return false;
	}
	bool ok = fwrite(body, 1, len, img) == len;
	free(body);
	if (fclose(img) != 0 || !ok || rename(tmp, cover) != 0) {
		remove(tmp);
		return false;
	}
	return true;
}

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

	// Queue construction writes metadata with a NULL URL before playback.
	// Preserve the identity of the actual JPEG, not the requested settings.
	char had[16], hash[MD5_HEX_LEN] = "";
	int px = 0;
	if (streamcache_store_read_tag(path, "cover_px", had, sizeof(had))) {
		px = atoi(had);
		streamcache_store_read_tag(path, "cover_hash", hash, sizeof(hash));
	}
	if (cover_url && *cover_url) {
		// albumart.c needs the track's exact stem, even after a size change.
		char cover[544], wanted[MD5_HEX_LEN];
		const char *dot = strrchr(path, '.');
		snprintf(cover, sizeof(cover), "%.*s.jpg", dot ? (int)(dot - path) : (int)strlen(path), path);
		md5_hex(cover_url, strlen(cover_url), wanted);
		struct stat st;
		if ((px != ytm_cover_px() || strcmp(hash, wanted) || stat(cover, &st) != 0 || st.st_size <= 0) &&
			fetch_cover(cover_url, cover)) {
			px = ytm_cover_px();
			strcpy(hash, wanted);
		}
	}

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
		fprintf(f, "cover_px=%d\n", px);
		if (hash[0]) {
			fprintf(f, "cover_hash=%s\n", hash);
		}
		bool ok = !ferror(f);
		if (fclose(f) != 0 || !ok || rename(tags_tmp, tags) != 0) {
			remove(tags_tmp);
		}
	}
}
