// A WEB_REMIX catalogue card, a TV library tile and the actual like target
// can all have different IDs. Resolve the selected item's commands only.
#include "ytm_favorite_targets.h"

#include <string.h>

#include "ytm_tv.h"

bool ytm_valid_id(const char *id) {
	return id && *id && strnlen(id, YTM_ID_MAX) < YTM_ID_MAX &&
		   strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == strlen(id);
}

bool ytm_read_id(const json_doc_t *doc, int tok, char id[YTM_ID_MAX]) {
	id[0] = '\0';
	if (tok < 0 || doc->toks[tok].type != JSON_STRING) {
		return false;
	}
	const json_tok_t *t = &doc->toks[tok];
	int len = t->end - t->start;
	if (len <= 0 || len >= YTM_ID_MAX) {
		return false;
	}
	memcpy(id, doc->text + t->start, (size_t)len);
	id[len] = '\0';
	if ((int)strlen(id) != len || !ytm_valid_id(id)) {
		id[0] = '\0';
		return false;
	}
	return true;
}

const char *ytm_bare_playlist(const char *id) { return strncmp(id, "VL", 2) == 0 ? id + 2 : id; }

// json_get() deliberately returns the first member. Do not accept conflicting
// values when decoding an account write or choosing its target.
int ytm_unique_member(const json_doc_t *doc, int object, const char *key) {
	int value = json_get(doc, object, key);
	if (value < 0) {
		return -1;
	}
	for (int i = value + 1; i < doc->count && doc->toks[i].start < doc->toks[object].end; i++) {
		char name[64];
		if (doc->toks[i].parent == object && json_str(doc, i, name, sizeof(name)) && !strcmp(name, key)) {
			return -2;
		}
	}
	return value;
}

bool ytm_can_check_playlist_favorite(const char *id) {
	if (!ytm_valid_id(id)) {
		return false;
	}
	const char *bare = ytm_bare_playlist(id);
	// RDCLAK collections are named like mixes but may expose a real save
	// toggle. Seeded radio and the special Liked Songs playlist never qualify.
	return *bare && strcmp(bare, "LM") && strncmp(bare, "OLAK", 4) && strncmp(bare, "MPRE", 4) &&
		   (strncmp(bare, "RD", 2) || (!strncmp(bare, "RDCLAK", 6) && bare[6]));
}

bool ytm_audio_playlist(const char *id) {
	return ytm_valid_id(id) && !strncmp(id, "OLAK5", 5) && id[5];
}

bool ytm_user_playlist_id(const char *bare) {
	return ytm_valid_id(bare) && !strncmp(bare, "PL", 2) && bare[2];
}

static bool target_from_like(const json_doc_t *doc, int cmd, const char *status, char id[YTM_ID_MAX]) {
	int state = ytm_unique_member(doc, cmd, "status");
	int target = ytm_unique_member(doc, cmd, "target");
	return state >= 0 && ytm_token_is(doc, state, status) && json_len(doc, target) == 1 &&
		   ytm_read_id(doc, ytm_unique_member(doc, target, "playlistId"), id);
}

bool ytm_playlist_restricted(const json_doc_t *doc, int item) {
	static const char *const flags[] = {"isEditable", "isOwner", "isOwned", "ownedByMe", "isOwnedByMe",
										"isOwnedByUser", "isPrivate", "isUnlisted", "deletePlaylistEndpoint",
										"playlistEditEndpoint"};
	if (item < 0) {
		return false;
	}
	// Inspect the selected playlist, not permissions on its individual videos.
	for (int i = item + 1; i < doc->count && doc->toks[i].start < doc->toks[item].end; i++) {
		int parent = doc->toks[i].parent;
		if (parent < 0 || doc->toks[parent].type != JSON_OBJECT) {
			continue;
		}
		if (ytm_token_is(doc, i, "contents") && doc->toks[i + 1].type == JSON_ARRAY) {
			int end = doc->toks[i + 1].end;
			while (i + 1 < doc->count && doc->toks[i + 1].start < end) {
				i++;
			}
			continue;
		}
		for (size_t j = 0; j < sizeof(flags) / sizeof(flags[0]); j++) {
			if (ytm_token_is(doc, i, flags[j]) && json_bool(doc, i + 1, true)) {
				return true;
			}
		}
		if ((ytm_token_is(doc, i, "privacyStatus") || ytm_token_is(doc, i, "privacy")) &&
			!ytm_token_is(doc, i + 1, "PUBLIC") && !ytm_token_is(doc, i + 1, "PRIVACY_PUBLIC")) {
			return true;
		}
	}
	return false;
}

static int tv_button_like(const json_doc_t *doc, int toggle, const char *key) {
	int endpoint = ytm_unique_member(doc, toggle, key);
	int auth = ytm_unique_member(doc, endpoint, "authDeterminedCommand");
	int command = ytm_unique_member(doc, auth, "authenticatedCommand");
	if (endpoint == -2 || auth == -2 || command == -2) {
		return -2;
	}
	return ytm_unique_member(doc, command, "likeEndpoint");
}

bool ytm_detail_target(const json_doc_t *doc, const ytm_collection_favorite_t *action,
					   char target[YTM_ID_MAX], bool *editable) {
	*editable = false;
	int root = json_root(doc);
	int content = ytm_unique_member(doc, root, "contents");
	int columns = ytm_find_in(doc, content, content, "twoColumnRenderer");
	if (json_get(doc, root, "error") >= 0 || columns < 0 ||
		ytm_find_in(doc, content, columns, "twoColumnRenderer") >= 0) {
		return false;
	}
	if (action->playlist) {
		int right = ytm_unique_member(doc, columns, "rightColumn");
		int list = ytm_unique_member(doc, right, "playlistVideoListRenderer");
		int flag = ytm_unique_member(doc, list, "isEditable");
		int id = ytm_unique_member(doc, list, "playlistId");
		const char *bare = ytm_bare_playlist(action->id);
		if (flag < 0 || doc->toks[flag].type != JSON_BOOL || id == -2 ||
			(id >= 0 && !ytm_token_is(doc, id, bare))) {
			return false;
		}
		if (json_bool(doc, flag, false)) {
			// Collaborators can also edit. Only a matching library detail can
			// be checked against the authenticated user's own playlists.
			if (action->want || id < 0 || !ytm_user_playlist_id(bare)) {
				return false;
			}
			*editable = true;
			// A competing like target in the left column must still fail below.
			strcpy(target, bare);
		} else if (action->owner_only || ytm_playlist_restricted(doc, columns) ||
				   ytm_playlist_restricted(doc, json_get(doc, root, "microformat"))) {
			return false;
		}
	}
	int left = ytm_unique_member(doc, columns, "leftColumn");
	int metadata = ytm_unique_member(doc, left, "entityMetadataRenderer");
	int buttons = ytm_unique_member(doc, metadata, "buttons");
	if (left == -2 || metadata == -2 || buttons == -2) {
		return false;
	}
	for (int i = 0; i < json_len(doc, buttons); i++) {
		int toggle = ytm_unique_member(doc, json_at(doc, buttons, i), "toggleButtonRenderer");
		if (toggle == -2) {
			return false;
		}
		int add = tv_button_like(doc, toggle, "defaultServiceEndpoint");
		int remove = tv_button_like(doc, toggle, "toggledServiceEndpoint");
		if (add == -1 && remove == -1) {
			continue;
		}
		int toggled = ytm_unique_member(doc, toggle, "isToggled");
		char on[YTM_ID_MAX], off[YTM_ID_MAX];
		if (target[0] || toggled < 0 || doc->toks[toggled].type != JSON_BOOL ||
			json_bool(doc, toggled, false) == action->want ||
			!target_from_like(doc, add, "LIKE", on) || !target_from_like(doc, remove, "INDIFFERENT", off) ||
			strcmp(on, off) || (action->playlist ? strcmp(on, ytm_bare_playlist(action->id)) : !ytm_audio_playlist(on))) {
			return false;
		}
		strcpy(target, on);
	}
	return target[0] != '\0';
}

// Both saved mixes and albums expose an active Library toggle. Other toggles
// on the same card (e.g. recommendations) are unrelated to removing the item.
static int library_remove_id(const json_doc_t *doc, int menu) {
	int items = json_path(doc, menu, "menuRenderer.items");
	for (int i = 0; i < json_len(doc, items); i++) {
		int toggle = json_get(doc, json_at(doc, items, i), "toggleMenuServiceItemRenderer");
		if (!json_obj_bool(doc, toggle, "isToggled", false)) {
			continue;
		}
		int like = json_path(doc, toggle, "toggledServiceEndpoint.likeEndpoint");
		int status = json_get(doc, like, "status");
		int id = json_path(doc, like, "target.playlistId");
		if (status >= 0 && ytm_token_is(doc, status, "INDIFFERENT") && id >= 0 &&
			doc->toks[id].end - doc->toks[id].start < YTM_ID_MAX) {
			return id;
		}
	}
	return -1;
}

// Only the selected card's play button and favourite commands are relevant.
// Other watchPlaylistEndpoints in the same menu include a seeded radio.
static bool catalog_target(const json_doc_t *doc, int item, const char *playlist, char out[YTM_ID_MAX]) {
	int overlay = json_get(doc, item, "overlay");
	if (overlay < 0) {
		overlay = json_get(doc, item, "thumbnailOverlay");
	}
	int endpoint = json_path(doc, overlay, "musicItemThumbnailOverlayRenderer.content."
							 "musicPlayButtonRenderer.playNavigationEndpoint.watchPlaylistEndpoint");
	int play = ytm_unique_member(doc, endpoint, "playlistId");
	char id[YTM_ID_MAX] = "";
	if (play != -1 && !ytm_read_id(doc, play, id)) {
		return false;
	}
	bool save = false;
	int menu = json_path(doc, item, "menu.menuRenderer.items");
	for (int i = 0; i < json_len(doc, menu); i++) {
		int row = json_at(doc, menu, i);
		const char *const paths[] = {"toggleMenuServiceItemRenderer.defaultServiceEndpoint.likeEndpoint",
									 "toggleMenuServiceItemRenderer.toggledServiceEndpoint.likeEndpoint",
									 "menuServiceItemRenderer.serviceEndpoint.likeEndpoint"};
		for (size_t j = 0; j < sizeof(paths) / sizeof(paths[0]); j++) {
			int like = json_path(doc, row, paths[j]);
			if (like < 0) {
				continue;
			}
			char target[YTM_ID_MAX];
			if (!target_from_like(doc, like, j == 1 ? "INDIFFERENT" : "LIKE", target) ||
				(id[0] && strcmp(id, target))) {
				return false;
			}
			save = true;
			strcpy(id, target);
		}
	}
	if (playlist) {
		return save && !strcmp(id, playlist);
	}
	if (!ytm_audio_playlist(id)) {
		return false;
	}
	strcpy(out, id);
	return true;
}

void ytm_album_actions(const json_doc_t *doc, int item, ytm_album_t *a) {
	int remove = library_remove_id(doc, json_get(doc, item, "menu"));
	json_str(doc, remove, a->remove_id, sizeof(a->remove_id));
	catalog_target(doc, item, NULL, a->audio_id);
}

void ytm_playlist_actions(const json_doc_t *doc, int item, ytm_playlist_t *p) {
	int menu = json_get(doc, item, "menu");
	if (menu >= 0) {
		const char *id = ytm_bare_playlist(p->id);
		int del = ytm_find_in(doc, menu, menu, "deletePlaylistEndpoint");
		int target = json_get(doc, del, "playlistId");
		p->can_delete = id[0] && target >= 0 && ytm_token_is(doc, target, id);
		int remove = library_remove_id(doc, menu);
		p->can_remove = id[0] && remove >= 0 && ytm_token_is(doc, remove, id);
		p->can_save = !p->can_delete && ytm_can_check_playlist_favorite(p->id) &&
					  !ytm_playlist_restricted(doc, item) && catalog_target(doc, item, id, NULL);
	}
}
