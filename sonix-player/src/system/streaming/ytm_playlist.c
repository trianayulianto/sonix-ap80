#include "ytm_playlist.h"
#include "ytm_album.h"

#include <string.h>

// User playlists only. In particular never edit LM (Liked Music), a radio
// mix or an album's audio playlist, even when listed under My Playlists.
bool ytm_playlist_edit_target(const char *browse_id) {
	return browse_id && !strncmp(browse_id, "VLPL", 4) && browse_id[4] && ytm_playlist_browse_valid(browse_id);
}

static bool matches(const json_doc_t *doc, int token, const char *id) {
	return token >= 0 && doc->toks[token].type == JSON_STRING &&
		   (size_t)(doc->toks[token].end - doc->toks[token].start) == strlen(id) &&
		   !memcmp(doc->text + doc->toks[token].start, id, strlen(id));
}

bool ytm_playlist_can_edit(const json_doc_t *doc, int menu, const ytm_playlist_t *row) {
	if (!ytm_playlist_edit_target(row->id)) {
		return false;
	}
	if (row->can_delete) {
		return true; // the card's delete target was verified against its own id
	}
	int items = json_path(doc, menu, "menuRenderer.items");
	for (int i = 0; i < json_len(doc, items); i++) {
		int nav = json_path(doc, json_at(doc, items, i), "menuNavigationItemRenderer.navigationEndpoint");
		if (matches(doc, json_path(doc, nav, "editPlaylistEndpoint.playlistId"), row->id + 2) ||
			matches(doc, json_path(doc, nav, "playlistEditorEndpoint.playlistId"), row->id + 2)) {
			return true;
		}
	}
	return false;
}

bool ytm_entry_valid(const char *id) {
	return id && id[0] && strlen(id) < YTM_ENTRY_MAX &&
		   !id[strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-+=/%")];
}

void ytm_playlist_entry(const json_doc_t *doc, int row, const char *browse_id, const char *video_id,
						char out[YTM_ENTRY_MAX]) {
	out[0] = '\0';
	if (!ytm_playlist_edit_target(browse_id)) {
		return;
	}
	// Trust only a remove action on this very row. Other menu items may
	// operate on unrelated playlists; a video id alone is never sufficient.
	int occurrence = json_path(doc, row, "playlistItemData.playlistSetVideoId");
	int items = json_path(doc, row, "menu.menuRenderer.items");
	for (int i = 0; i < json_len(doc, items); i++) {
		int edit = json_path(doc, json_at(doc, items, i), "menuServiceItemRenderer.serviceEndpoint.playlistEditEndpoint");
		if (!matches(doc, json_get(doc, edit, "playlistId"), browse_id + 2)) {
			continue;
		}
		int actions = json_get(doc, edit, "actions");
		for (int j = 0; j < json_len(doc, actions); j++) {
			int action = json_at(doc, actions, j);
			int set = json_get(doc, action, "setVideoId");
			if (matches(doc, json_get(doc, action, "action"), "ACTION_REMOVE_VIDEO") &&
				matches(doc, json_get(doc, action, "removedVideoId"), video_id) &&
				json_str(doc, set, out, YTM_ENTRY_MAX) && matches(doc, set, out) && ytm_entry_valid(out) &&
				(occurrence < 0 || matches(doc, occurrence, out))) {
				return;
			}
			out[0] = '\0';
		}
	}
}
