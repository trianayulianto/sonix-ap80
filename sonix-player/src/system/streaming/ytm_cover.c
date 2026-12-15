/* Track lists and Now Playing share the same URL. Prefer a sleeve over
 * a video still: centring the latter cannot undo padding inside the JPEG. */
#include "ytm_tv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ytm_favorite_targets.h"

bool ytm_cover(const json_doc_t *doc, int tok, char *out, size_t size) {
	int thumbs = ytm_find_in(doc, tok, tok, "thumbnails");
	long best = -1;
	out[0] = '\0';
	for (int i = 0; i < json_len(doc, thumbs); i++) {
		int item = json_at(doc, thumbs, i);
		char url[YTM_COVER_MAX];
		if (!json_obj_str(doc, item, "url", url, sizeof(url)) || !url[0] || strlen(url) == sizeof(url) - 1) {
			continue;
		}
		long w = json_obj_long(doc, item, "width", 0);
		long h = json_obj_long(doc, item, "height", 0);
		bool resizable = strstr(url, "googleusercontent.com") || strstr(url, "ggpht.com");
		long square = w > 0 && w == h ? w : 0;
		if (!w && !h && resizable) {
			square = 1;
		}
		if (square < best) {
			continue;
		}
		if (resizable) {
			char *eq = strrchr(url, '=');
			if (eq) {
				*eq = '\0';
			}
			int px = ytm_cover_px();
			size_t len = strlen(url);
			int n = snprintf(url + len, sizeof(url) - len, "=w%d-h%d-l90-rj", px, px);
			if (n < 0 || (size_t)n >= sizeof(url) - len) {
				continue;
			}
		}
		snprintf(out, size, "%s", url);
		best = square;
	}
	return best > 0;
}

// One request per TV page, after releasing its response. Only validated
// video IDs go to the catalogue, never a private playlist ID or its token.
void ytm_fill_covers(ytm_track_t *tracks, const ytm_video_id_t *missing, int count, unsigned version) {
	size_t size = sizeof("\"videoIds\":[]") + (sizeof(*missing) + 2) * count;
	char *fields = malloc(size);
	if (!fields) {
		return;
	}
	size_t used = 0;
	for (int i = 0; i < count; i++) {
		if (missing[i][0]) {
			used += snprintf(fields + used, size - used, "%s\"%s\"", used ? "," : "\"videoIds\":[", missing[i]);
		}
	}
	if (!used) {
		free(fields);
		return;
	}
	strcpy(fields + used, "]");
	json_doc_t doc;
	char *text = ytm_web_covers(fields, version, &doc);
	free(fields);
	if (!text) {
		return;
	}

	// The queue may omit unavailable songs or return them in another order.
	// Match the original ID, including repeated rows, not a title or hash.
	int rows = json_get(&doc, json_root(&doc), "queueDatas");
	for (int i = 0; i < json_len(&doc, rows); i++) {
		int item = json_path(&doc, json_at(&doc, rows, i), "content.playlistPanelVideoRenderer");
		char id[YTM_ID_MAX], url[YTM_COVER_MAX];
		if (!ytm_read_id(&doc, ytm_unique_member(&doc, item, "videoId"), id) ||
			!ytm_cover(&doc, json_get(&doc, item, "thumbnail"), url, sizeof(url)) || strncmp(url, "https://", 8)) {
			continue;
		}
		for (int j = 0; j < count; j++) {
			if (!strcmp(missing[j], id)) {
				strcpy(tracks[j].cover, url);
			}
		}
	}
	json_free(&doc);
	free(text);
}
