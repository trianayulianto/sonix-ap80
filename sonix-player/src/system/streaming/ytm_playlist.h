#ifndef YTM_PLAYLIST_H
#define YTM_PLAYLIST_H

#include "ytm.h"
#include "src/system/core/json.h"

// Editing a playlist's contents is distinct from liking or deleting it.
bool ytm_playlist_edit_target(const char *browse_id);
bool ytm_playlist_can_edit(const json_doc_t *doc, int menu, const ytm_playlist_t *row);
bool ytm_entry_valid(const char *id);
void ytm_playlist_entry(const json_doc_t *doc, int row, const char *browse_id, const char *video_id,
						char out[YTM_ENTRY_MAX]);

#endif
