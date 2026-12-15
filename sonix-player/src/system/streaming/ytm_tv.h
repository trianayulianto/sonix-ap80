#ifndef YTM_TV_H
#define YTM_TV_H

#include "src/system/core/json.h"
#include "ytm.h"

// Both renderers use InnerTube text, artwork, durations and account markers.
bool ytm_token_is(const json_doc_t *doc, int tok, const char *key);
int ytm_find_in(const json_doc_t *doc, int tok, int from, const char *key);
void ytm_text(const json_doc_t *doc, int obj, char *out, size_t size);
int ytm_duration(const char *s);
bool ytm_login_required(const json_doc_t *doc);

// Returns true for square artwork. Otherwise out holds the best fallback.
bool ytm_cover(const json_doc_t *doc, int tok, char *out, size_t size);
typedef char ytm_video_id_t[12];
char *ytm_web_covers(const char *fields, unsigned version, json_doc_t *doc);
void ytm_fill_covers(ytm_track_t *tracks, const ytm_video_id_t *missing, int count, unsigned version);

typedef struct {
	ytm_track_t *tracks;
	ytm_album_t *albums;
	ytm_playlist_t *playlists;
	bool ids_only; // the background favourites mirror needs no artwork
} ytm_tv_list_t;

#define YTM_CONT_MAX 1024
int ytm_tv_read(const char *id, const char *hl, const char *gl, int offset, int max,
				ytm_tv_list_t list, char continuation[YTM_CONT_MAX]);
bool ytm_tv_like(const char *hl, const char *gl, const char *key, const char *id, bool want,
				 unsigned generation, bool *refreshed);
bool ytm_tv_favorite_target(const char *hl, const char *gl, ytm_collection_favorite_t *action,
							char target[YTM_ID_MAX]);

#endif
