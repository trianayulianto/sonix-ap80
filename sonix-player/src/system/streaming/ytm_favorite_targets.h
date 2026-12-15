#ifndef YTM_FAVORITE_TARGETS_H
#define YTM_FAVORITE_TARGETS_H

#include "src/system/core/json.h"
#include "ytm.h"

bool ytm_valid_id(const char *id);
bool ytm_audio_playlist(const char *id);
bool ytm_can_check_playlist_favorite(const char *id);
bool ytm_user_playlist_id(const char *bare);
bool ytm_read_id(const json_doc_t *doc, int tok, char id[YTM_ID_MAX]);
const char *ytm_bare_playlist(const char *id);
int ytm_unique_member(const json_doc_t *doc, int object, const char *key);
void ytm_album_actions(const json_doc_t *doc, int item, ytm_album_t *album);
void ytm_playlist_actions(const json_doc_t *doc, int item, ytm_playlist_t *playlist);
bool ytm_playlist_restricted(const json_doc_t *doc, int item);
bool ytm_detail_target(const json_doc_t *doc, const ytm_collection_favorite_t *action,
					   char target[YTM_ID_MAX], bool *editable);

#endif
