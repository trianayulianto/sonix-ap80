#ifndef YTM_ALBUM_H
#define YTM_ALBUM_H

#include "ytm.h"
#include "src/system/core/json.h"

// Library actions target a playlist: an album's audio playlist or a
// playlist search result's browse id without the VL prefix.
typedef struct {
	char playlist_id[YTM_ID_MAX];
	bool favorite;
} ytm_album_state_t;

// A snapshot for the menu and the sync worker, never a network request.
ytm_album_state_t ytm_album_state(const char *browse_id);
bool ytm_playlist_id_valid(const char *id, bool audio_only);
bool ytm_playlist_browse_valid(const char *browse_id);
void ytm_playlist_observe(const char *browse_id, bool favorite);
void ytm_album_observe(const char *browse_id, const json_doc_t *doc, int card_or_header);
void ytm_album_changed(const char *playlist_id, bool favorite);
void ytm_album_forget(void);

#endif
