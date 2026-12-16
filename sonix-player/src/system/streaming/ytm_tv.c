#include "ytm_tv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/system/core/lang.h"
#include "src/system/net/http.h"
#include "ytm_favorite_targets.h"
#include "ytm_session.h"

#define TV_API "https://music.youtube.com/youtubei/v1/"
#define TV_VERSION "7.20250923.13.00"
#define TV_AGENT "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version"
#define PLAYLIST_API "https://www.googleapis.com/youtube/v3/playlists"

// The selected tab is authoritative. Other tabs can contain complete grids,
// including their own next-page tokens, even when the current one is empty.
static int list_container(const json_doc_t *doc, bool tracks, int *panel) {
	int root = json_root(doc);
	int next = json_get(doc, root, "continuationContents");
	if (next >= 0) {
		if (!tracks) {
			return json_get(doc, next, "gridContinuation");
		}
		int list = json_get(doc, next, "playlistVideoListContinuation");
		return list >= 0 ? list : json_get(doc, next, "verticalListContinuation");
	}
	int content = json_get(doc, root, "contents");
	int tab = ytm_find_in(doc, content, content, "tabRenderer");
	if (tab >= 0) {
		while (tab >= 0 && !json_obj_bool(doc, tab, "selected", false)) {
			tab = ytm_find_in(doc, content, tab, "tabRenderer");
		}
		content = json_get(doc, tab, "content");
		if (!tracks) {
			*panel = json_path(doc, content, "tvSurfaceContentRenderer.content");
		}
	}
	if (tracks) {
		int columns = ytm_find_in(doc, content, content, "twoColumnRenderer");
		int right = json_get(doc, columns, "rightColumn");
		if (right >= 0) {
			content = right;
			*panel = right;
		}
		int rows = ytm_find_in(doc, content, content, "playlistVideoListRenderer");
		if (rows < 0) {
			rows = ytm_find_in(doc, content, content, "verticalListRenderer");
		}
		if (rows >= 0) {
			return rows;
		}
	}
	return ytm_find_in(doc, content, content, "gridRenderer");
}

// TV replaces the entire list with one localized line when it is empty.
// A promo alongside other content or offering an action is not that state.
static bool empty_library_promo(const json_doc_t *doc, int panel) {
	int root = json_root(doc);
	int promo = json_get(doc, panel, "genericPromoRenderer");
	if (promo < 0 || json_len(doc, panel) != 1 || doc->toks[promo].type != JSON_OBJECT || json_len(doc, promo) > 2 ||
		json_get(doc, root, "error") >= 0 || json_get(doc, root, "alerts") >= 0) {
		return false;
	}
	int tracking = json_get(doc, promo, "trackingParams");
	if (tracking >= 0 && doc->toks[tracking].type != JSON_STRING) {
		return false;
	}
	int label = -1;
	for (int i = promo + 1; i < doc->count && doc->toks[i].start < doc->toks[promo].end; i++) {
		if (doc->toks[i].parent != promo || i + 1 == tracking) {
			continue;
		}
		if (label >= 0) {
			return false;
		}
		label = i + 1;
	}
	int runs = json_get(doc, label, "runs");
	int line = json_at(doc, runs, 0);
	int text = json_get(doc, line, "text");
	return json_len(doc, label) == 1 && json_len(doc, runs) == 1 && json_len(doc, line) == 1 &&
		   text >= 0 && doc->toks[text].type == JSON_STRING && doc->toks[text].end > doc->toks[text].start;
}

static bool parse_tile(const json_doc_t *doc, int tile, ytm_tv_list_t list, int index, int offset,
					   ytm_video_id_t *missing) {
	int meta = json_path(doc, tile, "metadata.tileMetadataRenderer");
	int header = json_path(doc, tile, "header.trackTileHeaderRenderer");
	char title[YTM_TITLE_MAX], id[YTM_ID_MAX], artist[YTM_NAME_MAX];
	ytm_text(doc, json_get(doc, meta, "title"), title, sizeof(title));
	if (!title[0]) {
		ytm_text(doc, json_get(doc, header, "title"), title, sizeof(title));
	}
	if (header < 0) {
		header = json_path(doc, tile, "header.tileHeaderRenderer");
	}
	ytm_text(doc, json_path(doc, meta, "lines.0.lineRenderer.items.0.lineItemRenderer.text"), artist, sizeof(artist));
	// contentId is also set on playlists. Only interpret it as a video in a
	// track list, never use its mere presence to classify cards.
	int endpoint = json_path(doc, tile, list.tracks ? "onSelectCommand.watchEndpoint" : "onSelectCommand.browseEndpoint");
	int target = ytm_unique_member(doc, endpoint, list.tracks ? "videoId" : "browseId");
	if (target == -1) {
		target = ytm_unique_member(doc, tile, "contentId");
	}
	if (!title[0] || !ytm_read_id(doc, target, id)) {
		return false;
	}
	if (list.tracks) {
		ytm_track_t *t = &list.tracks[index];
		memset(t, 0, sizeof(*t));
		t->id = ytm_id_for(id);
		t->track_number = offset + index + 1;
		t->streamable = true;
		t->sample_rate = 44100;
		t->bit_depth = 16;
		strcpy(t->title, title);
		strcpy(t->artist, artist);
		if (!ytm_cover(doc, header, t->cover, sizeof(t->cover)) && missing && strlen(id) == sizeof(*missing) - 1) {
			strcpy(missing[index], id);
		}
		int duration = json_get(doc, header, "duration");
		if (duration < 0) {
			int overlay = ytm_find_in(doc, tile, tile, "thumbnailOverlayTimeStatusRenderer");
			duration = json_get(doc, overlay, "text");
		}
		char length[32];
		ytm_text(doc, duration, length, sizeof(length));
		t->duration = ytm_duration(length);
	} else if (list.albums) {
		ytm_album_t *a = &list.albums[index];
		memset(a, 0, sizeof(*a));
		strcpy(a->id_text, id);
		a->id = ytm_id_for(id);
		strcpy(a->title, title);
		strcpy(a->artist, artist);
		ytm_cover(doc, header, a->cover, sizeof(a->cover));
	} else {
		ytm_playlist_t *p = &list.playlists[index];
		memset(p, 0, sizeof(*p));
		strcpy(p->id, id);
		strcpy(p->name, title);
		strcpy(p->owner, artist);
		p->can_save = ytm_can_check_playlist_favorite(id) && !ytm_playlist_restricted(doc, tile);
		p->owner_only = !p->can_save && ytm_user_playlist_id(ytm_bare_playlist(id));
		ytm_cover(doc, header, p->image, sizeof(p->image));
	}
	return true;
}

// Empty arrays are valid. Unknown layouts and nonempty lists with no
// decodable tiles are not: never silently present these as an empty account.
static int parse_page(const json_doc_t *doc, const char *id, ytm_tv_list_t list, int offset, int max, char *next,
					   ytm_video_id_t *missing) {
	int panel = -1;
	int container = list_container(doc, list.tracks != NULL, &panel);
	// A display-only promo must never clear the background favourites mirror.
	if (container < 0 && !offset && !list.ids_only &&
		((list.tracks && !strcmp(id, "VLLM")) || (list.playlists && !strcmp(id, "FEmusic_liked_playlists"))) &&
		empty_library_promo(doc, panel)) {
		next[0] = '\0';
		return 0;
	}
	int rows = json_get(doc, container, "items");
	if (rows < 0) {
		rows = json_get(doc, container, "contents");
	}
	if (rows < 0 || doc->toks[rows].type != JSON_ARRAY) {
		return -1;
	}
	int token = json_path(doc, container, "continuations.0.nextContinuationData.continuation");
	bool has_next = json_len(doc, json_get(doc, container, "continuations")) > 0;
	// Validate before publishing any rows to the GUI's shared result buffer.
	for (int row = rows + 1; row < doc->count && doc->toks[row].start < doc->toks[rows].end; row++) {
		if (doc->toks[row].parent != rows) {
			continue;
		}
		int item = json_get(doc, row, "continuationItemRenderer");
		if (item >= 0) {
			token = json_path(doc, item, "continuationEndpoint.continuationCommand.token");
			has_next = true;
		}
	}
	char value[YTM_CONT_MAX] = "";
	if (has_next && (token < 0 || doc->toks[token].end - doc->toks[token].start >= YTM_CONT_MAX ||
					 !json_str(doc, token, value, sizeof(value)) || !value[0] ||
					 strpbrk(value, "\"\\\r\n"))) {
		return -1; // An unreadable next page is not the end of the list.
	}
	int count = 0;
	for (int i = 0; i < json_len(doc, rows); i++) {
		int row = json_at(doc, rows, i);
		int tile = json_get(doc, row, "tileRenderer");
		if (tile >= 0 && count < max && parse_tile(doc, tile, list, count, offset, missing)) {
			count++;
		}
	}
	strcpy(next, value);
	return count || !json_len(doc, rows) ? count : -1;
}

// Only a login challenge can replay a request. The detail, ownership check
// and confirmed write share one login generation and one refresh budget.
static char *oauth_call(const char *url, const char *method, const char *body,
						unsigned version, bool *refreshed, json_doc_t *doc) {
	char access[YTM_ACCESS_MAX] = "";
	for (int attempt = 0; attempt < 2; attempt++) {
		const char *error;
		if (!ytm_session_bearer(access, version, attempt != 0, &error, refreshed)) {
			ytm_set_error("%s", error);
			return NULL;
		}
		char headers[YTM_ACCESS_MAX + 256];
		if (body) {
			snprintf(headers, sizeof(headers), "User-Agent: " TV_AGENT "\r\nOrigin: https://music.youtube.com\r\n"
					 "Authorization: Bearer %s\r\nX-Goog-Request-Time: %ld\r\n", access, (long)time(NULL));
		} else {
			snprintf(headers, sizeof(headers), "Authorization: Bearer %s\r\n", access);
		}
		http_req_t req = {.method = method, .body = body, .content_type = "application/json", .extra_headers = headers,
						  .want_error_body = true, .allow_empty_body = true, .no_redirect = true};
		char *text = NULL;
		int status = 0;
		size_t len;
		if (!http_request(url, &req, &text, &len, 6 * 1024 * 1024, 20, &status) || !text) {
			free(text);
			ytm_set_error("%s", tr("ytm_cannot_reach_ytm"));
			return NULL;
		}
		if (!ytm_session_current(version)) {
			free(text);
			ytm_set_error("%s", tr("ytm_not_signed_in"));
			return NULL;
		}
		if (!doc && status >= 200 && status < 300) {
			if (status == 204 && !len) {
				return text;
			}
			free(text);
			ytm_set_error("%s", tr("ytm_change_refused"));
			return NULL;
		}
		if (status == 200 && doc) {
			if (strlen(text) != len || !json_parse(text, doc)) {
				free(text);
				ytm_set_error("%s", tr("ytm_unreadable_reply"));
				return NULL;
			}
			if (!body || !ytm_login_required(doc)) {
				return text;
			}
			json_free(doc);
		} else if (status != 401) {
			free(text);
			ytm_set_error(tr("ytm_answered_with"), status);
			return NULL;
		}
		free(text);
		if (*refreshed || attempt) {
			ytm_session_refuse(true, version);
			ytm_set_error("%s", tr("ytm_login_rejected"));
			return NULL;
		}
	}
	return NULL;
}

static char *tv_call(const char *url, const char *hl, const char *gl, const char *fields,
					 unsigned version, bool *refreshed, json_doc_t *doc) {
	char body[YTM_CONT_MAX + 256];
	int n = snprintf(body, sizeof(body),
		"{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"" TV_VERSION "\","
		"\"hl\":\"%s\",\"gl\":\"%s\"},\"user\":{}},%s}", hl, gl, fields);
	if (n < 0 || (size_t)n >= sizeof(body)) {
		ytm_set_error("%s", tr("ytm_unreadable_reply"));
		return NULL;
	}
	return oauth_call(url, "POST", body, version, refreshed, doc);
}

int ytm_tv_read(const char *id, const char *hl, const char *gl, int offset, int max,
				ytm_tv_list_t list, char continuation[YTM_CONT_MAX]) {
	const char *value = offset ? continuation : id;
	if (!value || !*value || strpbrk(value, "\"\\\r\n") || strlen(value) >= YTM_CONT_MAX) {
		ytm_set_error("%s", tr("ytm_unreadable_reply"));
		return -1;
	}
	char fields[YTM_CONT_MAX + 32];
	snprintf(fields, sizeof(fields), "\"%s\":\"%s\"", offset ? "continuation" : "browseId", value);
	json_doc_t doc;
	bool refreshed = false;
	unsigned version = ytm_session_generation();
	char *text = tv_call(TV_API "browse?prettyPrint=false", hl, gl, fields, version, &refreshed, &doc);
	if (!text) {
		return -1;
	}
	// The GUI still uses the previous rows on error. Stage the tracks until
	// the optional second request finishes in the same account generation.
	ytm_track_t *out = list.tracks;
	ytm_track_t *page = out && !list.ids_only && max > 0 ? calloc(max, sizeof(*page)) : NULL;
	ytm_video_id_t *missing = page ? calloc(max, sizeof(*missing)) : NULL;
	if (page) {
		list.tracks = page;
	}
	char next[YTM_CONT_MAX];
	int count = parse_page(&doc, id, list, offset, max, next, missing);
	json_free(&doc);
	free(text);
	if (missing && count > 0) {
		ytm_fill_covers(page, missing, count, version);
	}
	free(missing);
	if (count < 0) {
		ytm_set_error("%s", tr("ytm_unreadable_reply"));
	} else if (page && !ytm_session_current(version)) {
		ytm_set_error("%s", tr("ytm_not_signed_in"));
		count = -1;
	} else {
		if (page) {
			memcpy(out, page, count * sizeof(*page));
		}
		strcpy(continuation, next);
	}
	free(page);
	return count;
}

static bool like_confirmed(const json_doc_t *doc, const char *expected, const char *key, const char *id) {
	int root = json_root(doc);
	int result = ytm_unique_member(doc, root, "status");
	if (result == -2 || (result >= 0 && !ytm_token_is(doc, result, "STATUS_SUCCEEDED"))) {
		return false;
	}
	int updates = ytm_unique_member(doc, root, "frameworkUpdates");
	int batch = ytm_unique_member(doc, updates, "entityBatchUpdate");
	int mutations = ytm_unique_member(doc, batch, "mutations");
	if (json_get(doc, root, "error") >= 0 || mutations < 0 || doc->toks[mutations].type != JSON_ARRAY) {
		return false;
	}
	bool found = false;
	for (int i = 0; i < json_len(doc, mutations); i++) {
		int payload = ytm_unique_member(doc, json_at(doc, mutations, i), "payload");
		int entity = ytm_unique_member(doc, payload, "likeStatusEntity");
		if (payload == -2 || entity == -2) {
			return false;
		}
		if (entity < 0) {
			continue;
		}
		// The response must unambiguously confirm this one action.
		int status = ytm_unique_member(doc, entity, "likeStatus");
		if (found || status < 0 || !ytm_token_is(doc, status, expected)) {
			return false;
		}
		// Some replies carry only status. An explicit target must agree.
		int target = ytm_unique_member(doc, entity, key);
		const char *other = !strcmp(key, "videoId") ? "playlistId" : "videoId";
		if (json_get(doc, entity, other) >= 0 || target == -2 || (target >= 0 && !ytm_token_is(doc, target, id))) {
			return false;
		}
		found = true;
	}
	return found;
}

bool ytm_tv_like(const char *hl, const char *gl, const char *key, const char *id, bool want,
				 unsigned generation, bool *refreshed) {
	const char *url = want ? TV_API "like/like?prettyPrint=false" : TV_API "like/removelike?prettyPrint=false";
	char fields[160];
	snprintf(fields, sizeof(fields), "\"target\":{\"%s\":\"%s\"}", key, id);
	json_doc_t doc;
	char *text = tv_call(url, hl, gl, fields, generation, refreshed, &doc);
	if (!text) {
		return false;
	}
	bool ok = like_confirmed(&doc, want ? "LIKE" : "INDIFFERENT", key, id) && ytm_session_current(generation);
	json_free(&doc);
	free(text);
	if (!ok) {
		ytm_set_error("%s", tr("ytm_change_refused"));
	}
	return ok;
}

// A public playlist can be readable and even editable without being ours.
// Look up the selected ID in mine=true, never by title or author display name.
static bool owns_playlist(ytm_collection_favorite_t *action, const char *id) {
	char page[512] = "";
	// Bound the work on the single account worker even if page tokens cycle.
	for (int i = 0; i < 20; i++) {
		char encoded[3 * sizeof(page) + 4], url[1800];
		http_url_encode(page, encoded, sizeof(encoded));
		snprintf(url, sizeof(url), PLAYLIST_API "?part=id&mine=true&maxResults=50%s%s",
				 page[0] ? "&pageToken=" : "", encoded);
		json_doc_t doc;
		char *text = oauth_call(url, "GET", NULL, action->generation, &action->refreshed, &doc);
		if (!text) {
			return false;
		}
		int root = json_root(&doc);
		int items = ytm_unique_member(&doc, root, "items");
		int next = ytm_unique_member(&doc, root, "nextPageToken");
		bool valid = json_get(&doc, root, "error") < 0 && items >= 0 && doc.toks[items].type == JSON_ARRAY && next != -2;
		bool found = false;
		for (int j = 0; valid && j < json_len(&doc, items); j++) {
			int key = ytm_unique_member(&doc, json_at(&doc, items, j), "id");
			valid = key >= 0 && doc.toks[key].type == JSON_STRING;
			if (valid && ytm_token_is(&doc, key, id)) {
				valid = !found;
				found = true;
			}
		}
		if (valid && !found && next != -1) {
			char token[sizeof(page)];
			valid = next >= 0 && doc.toks[next].end - doc.toks[next].start < (int)sizeof(token) &&
					json_str(&doc, next, token, sizeof(token)) && token[0] && strcmp(token, page);
			if (valid) {
				strcpy(page, token);
			}
		}
		json_free(&doc);
		free(text);
		if (valid && found) {
			return true;
		}
		if (!valid || next == -1) {
			ytm_set_error("%s", tr(valid ? "ytm_not_supported" : "ytm_unreadable_reply"));
			return false;
		}
	}
	ytm_set_error("%s", tr("ytm_unreadable_reply"));
	return false;
}

bool ytm_tv_favorite_target(const char *hl, const char *gl, ytm_collection_favorite_t *action,
							char target[YTM_ID_MAX]) {
	char fields[96];
	snprintf(fields, sizeof(fields), "\"browseId\":\"%s%s\"",
			 action->playlist && strncmp(action->id, "VL", 2) ? "VL" : "", action->id);
	json_doc_t doc;
	char *text = tv_call(TV_API "browse?prettyPrint=false", hl, gl, fields,
						 action->generation, &action->refreshed, &doc);
	if (!text) {
		return false;
	}
	target[0] = '\0';
	bool editable;
	bool ok = ytm_detail_target(&doc, action, target, &editable) && ytm_session_current(action->generation);
	json_free(&doc);
	free(text);
	if (!ok) {
		target[0] = '\0';
		ytm_set_error("%s", tr(action->playlist ? "ytm_not_supported" : "ytm_change_refused"));
		return false;
	}
	if (action->playlist) {
		if (editable && !owns_playlist(action, target)) {
			target[0] = '\0';
			return false;
		}
		action->playlist_action = editable ? YTM_PLAYLIST_OWNED : YTM_PLAYLIST_FAVORITE;
	}
	return true;
}

bool ytm_playlist_delete_confirmed(ytm_collection_favorite_t *action) {
	bool confirmed = action->delete_confirmed;
	action->delete_confirmed = false;
	if (!confirmed || action->playlist_action != YTM_PLAYLIST_OWNED || !action->oauth ||
		!action->playlist || action->want || !ytm_valid_id(action->id) || !ytm_user_playlist_id(action->target) ||
		strcmp(action->target, ytm_bare_playlist(action->id))) {
		ytm_set_error("%s", tr("ytm_not_supported"));
		return false;
	}
	action->playlist_action = YTM_PLAYLIST_UNCHECKED;
	char url[sizeof(PLAYLIST_API) + YTM_ID_MAX + 4];
	snprintf(url, sizeof(url), PLAYLIST_API "?id=%s", action->target);
	char *text = oauth_call(url, "DELETE", NULL, action->generation, &action->refreshed, NULL);
	if (!text) {
		return false;
	}
	free(text);
	ytm_set_error("%s", "");
	return true;
}
