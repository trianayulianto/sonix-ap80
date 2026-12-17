#include "ytm_album.h"

#include <pthread.h>
#include <string.h>

// Keep a little more than the page's 200 rows. An evicted album can always
// be resolved again by browsing it on the sync worker.
#define ALBUM_SLOTS 256
static struct {
	char browse_id[YTM_ID_MAX];
	ytm_album_state_t state;
} albums[ALBUM_SLOTS];
static int next_slot;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static ytm_album_state_t *lookup_locked(const char *browse_id) {
	for (int i = 0; i < ALBUM_SLOTS; i++) {
		if (!strcmp(albums[i].browse_id, browse_id)) {
			return &albums[i].state;
		}
	}
	return NULL;
}

ytm_album_state_t ytm_album_state(const char *browse_id) {
	pthread_mutex_lock(&lock);
	const ytm_album_state_t *found = lookup_locked(browse_id);
	ytm_album_state_t snapshot = found ? *found : (ytm_album_state_t){0};
	pthread_mutex_unlock(&lock);
	return snapshot;
}

void ytm_album_forget(void) {
	pthread_mutex_lock(&lock);
	memset(albums, 0, sizeof(albums));
	next_slot = 0;
	pthread_mutex_unlock(&lock);
}

void ytm_album_changed(const char *playlist_id, bool favorite) {
	pthread_mutex_lock(&lock);
	for (int i = 0; i < ALBUM_SLOTS; i++) {
		if (!strcmp(albums[i].state.playlist_id, playlist_id)) {
			albums[i].state.favorite = favorite;
		}
	}
	pthread_mutex_unlock(&lock);
}

// A playlist can be liked directly. An album must use its own audio
// playlist, never a radio mix that appears beside it on the same card.
bool ytm_playlist_id_valid(const char *id, bool audio_only) {
	size_t len = strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
	if (!len || len >= YTM_ID_MAX || id[len] || !strncmp(id, "MPRE", 4)) {
		return false;
	}
	return !audio_only || (len > 8 && !strncmp(id, "OLAK5uy_", 8));
}

bool ytm_playlist_browse_valid(const char *browse_id) {
	return !strncmp(browse_id, "VL", 2) && strlen(browse_id) < YTM_ID_MAX &&
		   ytm_playlist_id_valid(browse_id + 2, false);
}

static void remember(const char *browse_id, const char *playlist, int favorite) {
	pthread_mutex_lock(&lock);
	ytm_album_state_t *state = lookup_locked(browse_id);
	if (!state) {
		strcpy(albums[next_slot].browse_id, browse_id);
		state = &albums[next_slot].state;
		next_slot = (next_slot + 1) % ALBUM_SLOTS;
	}
	if (strcmp(state->playlist_id, playlist)) {
		state->favorite = false;
	}
	strcpy(state->playlist_id, playlist);
	if (favorite >= 0) {
		state->favorite = favorite;
	}
	pthread_mutex_unlock(&lock);
}

void ytm_playlist_observe(const char *browse_id, bool favorite) {
	if (ytm_playlist_browse_valid(browse_id)) {
		remember(browse_id, browse_id + 2, favorite);
	}
}

static bool audio_id(const json_doc_t *doc, int token, char *out) {
	char id[YTM_ID_MAX];
	if (!json_str(doc, token, id, sizeof(id)) ||
		(size_t)(doc->toks[token].end - doc->toks[token].start) != strlen(id) || !ytm_playlist_id_valid(id, true)) {
		return false;
	}
	strcpy(out, id);
	return true;
}

void ytm_album_observe(const char *browse_id, const json_doc_t *doc, int node) {
	if (!browse_id[0] || strlen(browse_id) >= YTM_ID_MAX || node < 0 || node >= doc->count) {
		return;
	}
	char playlist[YTM_ID_MAX] = "";
	int favorite = -1; // a play button alone says nothing about Library membership
	char status[16];
	if (audio_id(doc, json_get(doc, node, "audioPlaylistId"), playlist) &&
		json_obj_str(doc, node, "likeStatus", status, sizeof(status))) {
		favorite = !strcmp(status, "LIKE");
	}

	// Only the album card/header, never the tracks or recommendations below it.
	int end = node == json_root(doc) ? 0 : doc->toks[node].end;
	for (int i = node; i < doc->count && doc->toks[i].start < end; i++) {
		if (doc->toks[i].type != JSON_OBJECT) {
			continue;
		}
		bool on = json_obj_bool(doc, i, "isToggled", false);
		int like = json_path(doc, i, on ? "toggledServiceEndpoint.likeEndpoint" : "defaultServiceEndpoint.likeEndpoint");
		if (json_obj_str(doc, like, "status", status, sizeof(status)) &&
			!strcmp(status, on ? "INDIFFERENT" : "LIKE") &&
			audio_id(doc, json_path(doc, like, "target.playlistId"), playlist)) {
			favorite = on;
			break;
		}
		int button = json_get(doc, i, "likeButtonRenderer");
		if (audio_id(doc, json_path(doc, button, "target.playlistId"), playlist)) {
			if (json_obj_str(doc, button, "likeStatus", status, sizeof(status))) {
				favorite = !strcmp(status, "LIKE");
			}
			break;
		}
		if (!playlist[0] && !audio_id(doc, json_get(doc, i, "audioPlaylistId"), playlist) &&
			!audio_id(doc, json_path(doc, i, "watchEndpoint.playlistId"), playlist)) {
			audio_id(doc, json_path(doc, i, "watchPlaylistEndpoint.playlistId"), playlist);
		}
	}
	if (playlist[0]) {
		remember(browse_id, playlist, favorite);
	}
}
