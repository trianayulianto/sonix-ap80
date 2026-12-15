#include "ytm.h"

#include <ctype.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/core/json.h"
#include "src/system/core/lang.h"
#include "src/system/device/system.h"
#include "src/system/net/http.h"
#include "ytm_favorite_targets.h"
#include "ytm_session.h"
#include "ytm_tv.h"

// YouTube Music, spoken to the way its own clients do: InnerTube, the JSON API
// behind music.youtube.com and the apps (youtubei/v1/...).
//
// Three clients, each with its own authentication:
//
//   * catalogue (search, browse): WEB_REMIX, the music.youtube.com web client.
//     Its answers are the "renderer" trees the website draws from. Anonymous
//     works for everything except the account's own library; signed in, the
//     browser's cookie session rides along (see ytm_auth.h) -- an OAuth token
//     is never sent to WEB_REMIX.
//   * account library under Google OAuth: TVHTML5, plus the Data API
//     for ownership and deletion of the user's own playlists (ytm_tv.c).
//   * player (where is the audio): a client whose stream URLs are plain --
//     no signature cipher, no 'n' parameter to run through YouTube's
//     JavaScript, no PO token, no SABR. Which clients still qualify changes
//     every few months; the list below follows what the Morphe patches
//     (github.com/MorpheApp/morphe-patches, ClientType.java) use, and the
//     order can be changed with [ytmusic] player_clients without a rebuild.
//
// Everything here blocks: call from worker threads only.

#define YTM_TIMEOUT_SECS 20
#define YTM_BODY_LIMIT (6 * 1024 * 1024) // a search answer is a few hundred KB

#define YTM_MUSIC_API "https://music.youtube.com/youtubei/v1/"
#define YTM_PLAYER_API "https://youtubei.googleapis.com/youtubei/v1/player?prettyPrint=false"

#define WEB_REMIX_VERSION_DEFAULT "1.20251110.03.00"
#define WEB_REMIX_UA                                                                                           \
	"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 "      \
	"Safari/537.36"

#define COVER_PX_DEFAULT 320
#define AUTH_HEADERS_MAX (YTM_AUTH_COOKIE_MAX + 512)

// ---------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------

static char web_remix_version[48];
static char hl[8] = "en";
static char gl[8]; // [ytmusic] gl in the config; empty: follow the UI language, see region()

// The region YouTube Music tailors its catalogue to (new releases, charts,
// what is offered at all). Nobody should get another country's: with no
// "gl" in the config it follows the interface language, and English or a
// language without one clear country gets US, YouTube's own default.
static const char *region(void) {
	if (gl[0]) {
		return gl;
	}
	static const struct {
		const char *lang, *gl;
	} by_lang[] = {
		{"Čeština", "CZ"},	 {"Deutsch", "DE"},	 {"Español", "ES"},	   {"Français", "FR"},
		{"Italiano", "IT"},	 {"Japanese", "JP"}, {"Nederlands", "NL"}, {"Polski", "PL"},
		{"Português BR", "BR"}, {"Russian", "RU"},
	};
	const char *ui = lang_current();
	for (size_t i = 0; ui && i < sizeof(by_lang) / sizeof(by_lang[0]); i++) {
		if (strcmp(ui, by_lang[i].lang) == 0) {
			return by_lang[i].gl;
		}
	}
	return "US";
}

static char player_clients[128];
static int cover_px = COVER_PX_DEFAULT;

static __thread char last_error[256];

// The visitor id YouTube hands every anonymous client (responseContext.
// visitorData). A player request without one is far more likely to meet "Sign
// in to confirm you're not a bot"; with one it looks like the same visitor
// that just searched. Taken from every catalogue answer, renewed on refusal.
static char visitor_id[256];
static pthread_mutex_t visitor_lock = PTHREAD_MUTEX_INITIALIZER;

const char *ytm_last_error(void) { return last_error; }

void ytm_set_error(const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	vsnprintf(last_error, sizeof(last_error), fmt, args);
	va_end(args);
}

static void clear_error(void) { last_error[0] = '\0'; }

// ---------------------------------------------------------------------------
// quality
// ---------------------------------------------------------------------------

static int quality = YTM_QUALITY_OPUS160;

int ytm_get_quality(void) { return quality; }
void ytm_set_quality(int q) {
	if (q != YTM_QUALITY_AAC128 && q != YTM_QUALITY_OPUS160) {
		return;
	}
	quality = q;
	config_set_int("ytmusic", "quality", quality);
	config_save();
}
const char *ytm_expected_mime(void) { return quality == YTM_QUALITY_AAC128 ? "audio/aac" : "audio/opus"; }

// ---------------------------------------------------------------------------
// identifiers
// ---------------------------------------------------------------------------

#define REGISTRY_SIZE 8192 // power of two

typedef struct {
	long id;
	char key[YTM_ID_MAX];
} reg_entry_t;

static reg_entry_t *registry;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;

static long fnv31(const char *s) {
	uint32_t h = 2166136261u;
	for (; *s; s++) {
		h ^= (uint8_t)*s;
		h *= 16777619u;
	}
	h &= 0x7FFFFFFF;
	return h ? (long)h : 1; // 0 means "none" everywhere in the page code
}

long ytm_id_for(const char *key) {
	if (!key || !key[0]) {
		return 0;
	}
	long id = fnv31(key);
	pthread_mutex_lock(&registry_lock);
	if (!registry) {
		registry = calloc(REGISTRY_SIZE, sizeof(*registry));
	}
	if (registry) {
		unsigned slot = (unsigned)id & (REGISTRY_SIZE - 1);
		for (int probe = 0; probe < 16; probe++) {
			reg_entry_t *e = &registry[(slot + probe) & (REGISTRY_SIZE - 1)];
			if (e->id == id && strcmp(e->key, key) == 0) {
				break;
			}
			if (e->id == 0 || probe == 15) {
				// Full neighbourhood: the oldest-looking slot is reused. The
				// cost of losing an entry is one unplayable row until relisted.
				e->id = id;
				snprintf(e->key, sizeof(e->key), "%s", key);
				break;
			}
		}
	}
	pthread_mutex_unlock(&registry_lock);
	return id;
}

bool ytm_key_for(long id, char *out, size_t size) {
	bool found = false;
	pthread_mutex_lock(&registry_lock);
	if (registry && id > 0) {
		unsigned slot = (unsigned)id & (REGISTRY_SIZE - 1);
		for (int probe = 0; probe < 16; probe++) {
			reg_entry_t *e = &registry[(slot + probe) & (REGISTRY_SIZE - 1)];
			if (e->id == id) {
				snprintf(out, size, "%s", e->key);
				found = true;
				break;
			}
			if (e->id == 0) {
				break;
			}
		}
	}
	pthread_mutex_unlock(&registry_lock);
	return found;
}

void ytm_init(void) {
	snprintf(web_remix_version, sizeof(web_remix_version), "%s",
			 config_get("ytmusic", "web_remix_version", WEB_REMIX_VERSION_DEFAULT));
	snprintf(hl, sizeof(hl), "%s", config_get("ytmusic", "hl", "en"));
	snprintf(gl, sizeof(gl), "%s", config_get("ytmusic", "gl", ""));
	snprintf(player_clients, sizeof(player_clients), "%s",
			 config_get("ytmusic", "player_clients", "visionos,visionos_102,android_vr"));
	cover_px = (int)config_get_int("ytmusic", "cover_size", COVER_PX_DEFAULT);
	quality = (int)config_get_int("ytmusic", "quality", YTM_QUALITY_OPUS160) == YTM_QUALITY_AAC128 ? YTM_QUALITY_AAC128
																							   : YTM_QUALITY_OPUS160;
	if (cover_px < 60 || cover_px > 1200) {
		cover_px = COVER_PX_DEFAULT;
	}

	ytm_session_load();
	printf("ytmusic: %s, player clients %s\n", ytm_logged_in() ? "saved session" : "anonymous", player_clients);
}

// Search and playback also work without credentials.
bool ytm_configured(void) { return true; }

// ---------------------------------------------------------------------------
// small text helpers
// ---------------------------------------------------------------------------

// Appends `s` to a JSON string literal under construction, escaped.
static void json_escape(const char *s, char *out, size_t size) {
	size_t n = 0;
	for (; s && *s && n + 7 < size; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') {
			out[n++] = '\\';
			out[n++] = (char)c;
		} else if (c < 0x20) {
			n += (size_t)snprintf(out + n, size - n, "\\u%04x", c);
		} else {
			out[n++] = (char)c;
		}
	}
	out[n] = '\0';
}

// ---------------------------------------------------------------------------
// InnerTube requests
// ---------------------------------------------------------------------------

static void remember_visitor(const json_doc_t *doc) {
	char visitor[256] = "";
	int rc = json_get(doc, json_root(doc), "responseContext");
	if (rc >= 0 && json_obj_str(doc, rc, "visitorData", visitor, sizeof(visitor)) && visitor[0]) {
		pthread_mutex_lock(&visitor_lock);
		snprintf(visitor_id, sizeof(visitor_id), "%s", visitor);
		pthread_mutex_unlock(&visitor_lock);
	}
}

// POSTs `{"context":{...WEB_REMIX...}, <fields>}` to music.youtube.com.
// `fields` is the rest of the object body, without the braces, may be "".
// On success *doc is parsed and *text owns the response (free both).
static bool web_request(const char *endpoint, const char *query, const char *fields, char **text, json_doc_t *doc,
						bool account, const ytm_auth_t *probe, const unsigned *expected) {
	*text = NULL;
	char url[2600];
	snprintf(url, sizeof(url), YTM_MUSIC_API "%s?prettyPrint=false%s%s", endpoint, query && query[0] ? "&" : "",
			 query ? query : "");

	size_t body_size = strlen(fields ? fields : "") + 512;
	char *body = malloc(body_size);
	if (!body) {
		ytm_set_error("%s", tr("out_of_memory"));
		return false;
	}
	snprintf(body, body_size,
			 "{\"context\":{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"%s\",\"hl\":\"%s\",\"gl\":"
			 "\"%s\"},\"user\":{}}%s%s}",
			 web_remix_version, hl, region(), fields && fields[0] ? "," : "", fields ? fields : "");

	char *headers = malloc(AUTH_HEADERS_MAX);
	if (!headers) {
		free(body);
		ytm_set_error("%s", tr("out_of_memory"));
		return false;
	}
	http_req_t req = {0};
	req.method = "POST";
	req.body = body;
	req.content_type = "application/json";
	req.extra_headers = headers;
	req.want_error_body = true;
	size_t len = 0;
	int status = 0;
	ytm_auth_t snapshot;
	unsigned version = 0;
	const ytm_auth_t *cookie = probe;
	if (!cookie && ytm_cookie_copy(&snapshot, &version)) {
		cookie = &snapshot;
	}
	int n = snprintf(headers, AUTH_HEADERS_MAX,
					 "User-Agent: " WEB_REMIX_UA "\r\nOrigin: https://music.youtube.com\r\nReferer: "
					 "https://music.youtube.com/\r\nX-Youtube-Client-Name: 67\r\nX-Youtube-Client-Version: "
					 "%s\r\n", web_remix_version);
	bool signed_in = cookie && n > 0 && (size_t)n < AUTH_HEADERS_MAX &&
					 ytm_auth_headers(cookie, (long)time(NULL), headers + n, AUTH_HEADERS_MAX - (size_t)n);
	if (((account || cookie) && !signed_in) || (expected && *expected != version)) {
		free(headers);
		free(body);
		ytm_set_error("%s", tr("ytm_not_signed_in"));
		return false;
	}
	req.no_redirect = signed_in;
	req.allow_empty_body = true;
	bool ok = http_request(url, &req, text, &len, YTM_BODY_LIMIT, YTM_TIMEOUT_SECS, &status);
	// Only public catalogue reads can fall back to anonymous. Nothing on
	// this path can invalidate the separate TV bearer.
	if (signed_in && !account && (status == 401 || status == 403)) {
		free(*text);
		*text = NULL;
		headers[n] = '\0';
		ok = http_request(url, &req, text, &len, YTM_BODY_LIMIT, YTM_TIMEOUT_SECS, &status);
	}
	free(headers);
	free(body);
	bool refused = false;
	if (account && !probe && !ytm_session_current(version)) {
		ytm_set_error("%s", tr("ytm_not_signed_in"));
	} else if (account && status == 401) {
		refused = true;
	} else if (!ok || !*text) {
		ytm_set_error("%s", tr("ytm_cannot_reach_ytm"));
	} else if (status >= 400) {
		ytm_set_error(tr("ytm_answered_with"), status);
	} else if (!json_parse(*text, doc)) {
		ytm_set_error("%s", tr("ytm_unreadable_reply"));
	} else if (account && ytm_login_required(doc)) {
		json_free(doc);
		refused = true;
	} else {
		remember_visitor(doc);
		return true;
	}
	if (refused) {
		if (!probe) {
			ytm_session_refuse(false, version);
		}
		ytm_set_error("%s", tr("ytm_login_rejected"));
	}
	free(*text);
	*text = NULL;
	return false;
}

static bool web_call(const char *endpoint, const char *query, const char *fields, char **text, json_doc_t *doc,
					 bool account, const ytm_auth_t *probe) {
	return web_request(endpoint, query, fields, text, doc, account, probe, NULL);
}

// A fresh visitor id: any cheap catalogue call hands one out.
static void renew_visitor(void) {
	char *text = NULL;
	json_doc_t doc;
	pthread_mutex_lock(&visitor_lock);
	visitor_id[0] = '\0';
	pthread_mutex_unlock(&visitor_lock);
	if (web_call("browse", NULL, "\"browseId\":\"FEmusic_home\"", &text, &doc, false, NULL)) {
		json_free(&doc);
		free(text);
	}
}

static void current_visitor(char *out, size_t size) {
	pthread_mutex_lock(&visitor_lock);
	// URL-decoded: the id arrives percent-encoded ("...%3D%3D").
	size_t n = 0;
	for (const char *p = visitor_id; *p && n + 1 < size; p++) {
		if (p[0] == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
			char hex[3] = {p[1], p[2], 0};
			out[n++] = (char)strtol(hex, NULL, 16);
			p += 2;
		} else {
			out[n++] = *p;
		}
	}
	out[n] = '\0';
	pthread_mutex_unlock(&visitor_lock);
}

// ---------------------------------------------------------------------------
// walking renderer trees
//
// InnerTube answers are deep and change shape between pages (and over time).
// Instead of fixed paths, items are found by renderer name anywhere in the
// tree, and fields by key anywhere inside the item. The tokens are in document
// order, so "inside" is simply "between the item's first and last token".
// ---------------------------------------------------------------------------

bool ytm_token_is(const json_doc_t *doc, int tok, const char *key) {
	const json_tok_t *t = &doc->toks[tok];
	size_t n = strlen(key);
	return t->type == JSON_STRING && (size_t)(t->end - t->start) == n && memcmp(doc->text + t->start, key, n) == 0;
}

// Is token `tok` a key (a string whose parent is an object)?
static bool is_key(const json_doc_t *doc, int tok) {
	int p = doc->toks[tok].parent;
	return doc->toks[tok].type == JSON_STRING && p >= 0 && doc->toks[p].type == JSON_OBJECT;
}

// The token one past everything inside `tok`.
static int tok_end(const json_doc_t *doc, int tok) {
	int end = doc->toks[tok].end;
	int i = tok + 1;
	while (i < doc->count && doc->toks[i].start < end) {
		i++;
	}
	return i;
}

// The value of the first `key` found inside `tok` (at any depth), after token
// `from` (exclusive; pass `tok` to search all). -1 when absent.
int ytm_find_in(const json_doc_t *doc, int tok, int from, const char *key) {
	if (tok < 0) {
		return -1;
	}
	int end = tok_end(doc, tok);
	for (int i = from + 1; i < end; i++) {
		if (is_key(doc, i) && ytm_token_is(doc, i, key)) {
			return i + 1 < doc->count ? i + 1 : -1;
		}
	}
	return -1;
}

static bool find_str(const json_doc_t *doc, int tok, const char *key, char *out, size_t size) {
	out[0] = '\0';
	int v = ytm_find_in(doc, tok, tok, key);
	return v >= 0 && json_str(doc, v, out, size) && out[0];
}

// Account endpoints sometimes return a sign-in page with HTTP 200. An
// incidental login button inside an authenticated page is not a refusal.
bool ytm_login_required(const json_doc_t *doc) {
	int root = json_root(doc);
	int groups = json_path(doc, root, "responseContext.serviceTrackingParams");
	bool anonymous = false;
	for (int i = 0; i < json_len(doc, groups); i++) {
		int params = json_get(doc, json_at(doc, groups, i), "params");
		for (int j = 0; j < json_len(doc, params); j++) {
			int param = json_at(doc, params, j);
			char key[32], value[8];
			if (json_obj_str(doc, param, "key", key, sizeof(key)) &&
				(!strcmp(key, "logged_in") || !strcmp(key, "yt_li")) &&
				json_obj_str(doc, param, "value", value, sizeof(value))) {
				if (!strcmp(value, "1")) {
					return false;
				}
				anonymous |= !strcmp(value, "0");
			}
		}
	}
	return anonymous || (ytm_find_in(doc, root, root, "signInEndpoint") >= 0 &&
						 ytm_find_in(doc, root, root, "messageRenderer") >= 0);
}

// The concatenated text of a {"runs":[{"text":..},..]} or {"simpleText":..}.
void ytm_text(const json_doc_t *doc, int obj, char *out, size_t size) {
	out[0] = '\0';
	if (obj >= 0 && doc->toks[obj].type == JSON_STRING) {
		json_str(doc, obj, out, size);
		return;
	}
	if (obj < 0 || doc->toks[obj].type != JSON_OBJECT) {
		return;
	}
	int simple = json_get(doc, obj, "simpleText");
	if (simple < 0) {
		simple = json_get(doc, obj, "content");
	}
	if (simple >= 0) {
		json_str(doc, simple, out, size);
		return;
	}
	int runs = json_get(doc, obj, "runs");
	int n = json_len(doc, runs);
	size_t used = 0;
	for (int i = 0; i < n && used + 1 < size; i++) {
		char piece[256];
		if (json_obj_str(doc, json_at(doc, runs, i), "text", piece, sizeof(piece))) {
			used += (size_t)snprintf(out + used, size - used, "%s", piece);
		}
	}
}

// The largest thumbnail inside `tok`, resized to cover_px when it is a
// googleusercontent one (those take size parameters after '=').
void ytm_cover(const json_doc_t *doc, int tok, char *out, size_t size) {
	out[0] = '\0';
	if (tok < 0) {
		return;
	}
	int thumbs = ytm_find_in(doc, tok, tok, "thumbnails");
	int n = json_len(doc, thumbs);
	if (n <= 0) {
		return;
	}
	char url[YTM_COVER_MAX];
	if (!json_obj_str(doc, json_at(doc, thumbs, n - 1), "url", url, sizeof(url))) {
		return;
	}
	if (strstr(url, "googleusercontent.com") || strstr(url, "ggpht.com")) {
		char *eq = strrchr(url, '=');
		if (eq) {
			*eq = '\0';
		}
		snprintf(out, size, "%s=w%d-h%d-l90-rj", url, cover_px, cover_px);
	} else {
		snprintf(out, size, "%s", url);
	}
}

// "3:45" or "1:02:03" -> seconds; 0 when not a duration.
int ytm_duration(const char *s) {
	int total = 0, parts = 0;
	const char *p = s;
	while (*p) {
		if (!isdigit((unsigned char)*p)) {
			return 0;
		}
		int v = 0;
		while (isdigit((unsigned char)*p)) {
			if (v > (INT_MAX - (*p - '0')) / 10) {
				return 0;
			}
			v = v * 10 + (*p - '0');
			p++;
		}
		if (total > (INT_MAX - v) / 60) {
			return 0;
		}
		total = total * 60 + v;
		parts++;
		if (*p == ':') {
			p++;
		} else if (*p) {
			return 0;
		}
	}
	return parts >= 2 ? total : 0;
}

// The pageType of the browseEndpoint inside run/item `tok`, with its browseId.
static bool browse_target(const json_doc_t *doc, int tok, char *page_type, size_t pt_size, char *browse_id,
						  size_t id_size) {
	page_type[0] = browse_id[0] = '\0';
	int be = ytm_find_in(doc, tok, tok, "browseEndpoint");
	if (be < 0) {
		return false;
	}
	int id = ytm_unique_member(doc, be, "browseId");
	if (id_size < YTM_ID_MAX || !ytm_read_id(doc, id, browse_id)) {
		return false;
	}
	find_str(doc, be, "pageType", page_type, pt_size);
	return browse_id[0] != '\0';
}

// Iterates every renderer named `name`: calls `each` with the renderer's
// object token. Stops when `each` returns false.
typedef bool (*renderer_cb)(const json_doc_t *doc, int obj, void *user);

static void for_each_renderer(const json_doc_t *doc, const char *name, renderer_cb each, void *user) {
	for (int i = 0; i < doc->count; i++) {
		if (is_key(doc, i) && ytm_token_is(doc, i, name) && i + 1 < doc->count && doc->toks[i + 1].type == JSON_OBJECT) {
			if (!each(doc, i + 1, user)) {
				return;
			}
			i = tok_end(doc, i + 1) - 1;
		}
	}
}

// ---------------------------------------------------------------------------
// continuations: page two of anything
// ---------------------------------------------------------------------------

// One remembered "next page" per thread, tagged with what list it belongs to.
static __thread char cont_owner[300];
static __thread char cont_token[YTM_CONT_MAX];
static __thread bool cont_is_command; // continuationCommand (body) vs nextContinuationData (URL)

static void remember_continuation(const json_doc_t *doc, const char *owner) {
	cont_owner[0] = cont_token[0] = '\0';
	int root = json_root(doc);
	int ncd = ytm_find_in(doc, root, root, "nextContinuationData");
	if (ncd >= 0 && json_obj_str(doc, ncd, "continuation", cont_token, sizeof(cont_token))) {
		cont_is_command = false;
	} else {
		int cc = ytm_find_in(doc, root, root, "continuationCommand");
		if (cc >= 0 && json_obj_str(doc, cc, "token", cont_token, sizeof(cont_token))) {
			cont_is_command = true;
		}
	}
	if (cont_token[0]) {
		snprintf(cont_owner, sizeof(cont_owner), "%s", owner);
	}
}

// Makes the next call for `owner`: returns false (and 0 items is the answer)
// when there is no next page for it.
static bool continue_call(const char *endpoint, const char *owner, char **text, json_doc_t *doc, bool account) {
	if (!cont_token[0] || strcmp(cont_owner, owner) != 0) {
		return false;
	}
	char token[1024];
	snprintf(token, sizeof(token), "%s", cont_token);
	cont_token[0] = '\0';
	if (cont_is_command) {
		char fields[1200];
		snprintf(fields, sizeof(fields), "\"continuation\":\"%s\"", token);
		return web_call(endpoint, NULL, fields, text, doc, account, NULL);
	}
	char enc[2048], query[4200];
	http_url_encode(token, enc, sizeof(enc));
	snprintf(query, sizeof(query), "ctoken=%s&continuation=%s&type=next", enc, enc);
	return web_call(endpoint, query, "", text, doc, account, NULL);
}

// Whether the last request on this thread left a next page behind. A search
// answer holds about twenty rows, well under the page limit the page uses to
// guess there is more, so the search screens ask this instead.
bool ytm_more_pages(void) { return cont_token[0] != '\0'; }

// ---------------------------------------------------------------------------
// parsing list items
// ---------------------------------------------------------------------------

typedef struct {
	ytm_track_t *out;
	int max;
	int count;
	// Filled in for album pages, where rows leave artist/album/cover out.
	const char *album_title;
	const char *album_id;
	const char *album_artist;
	const char *album_cover;
} track_sink_t;

static bool track_from_item(const json_doc_t *doc, int item, void *user) {
	track_sink_t *sink = user;
	if (sink->count >= sink->max) {
		return false;
	}

	char video_id[24] = "";
	int pid = ytm_find_in(doc, item, item, "playlistItemData");
	if (pid >= 0) {
		json_obj_str(doc, pid, "videoId", video_id, sizeof(video_id));
	}
	if (!video_id[0]) {
		int we = ytm_find_in(doc, item, item, "watchEndpoint");
		if (we >= 0) {
			json_obj_str(doc, we, "videoId", video_id, sizeof(video_id));
		}
	}
	if (!video_id[0]) {
		return true; // a header row, an artist, a "show all": not a song
	}

	ytm_track_t *t = &sink->out[sink->count];
	memset(t, 0, sizeof(*t));
	t->id = ytm_id_for(video_id);
	t->streamable = true;
	t->sample_rate = 44100;
	t->bit_depth = 16;

	int flex = json_get(doc, item, "flexColumns");
	int columns = json_len(doc, flex);
	for (int c = 0; c < columns; c++) {
		int col = ytm_find_in(doc, json_at(doc, flex, c), json_at(doc, flex, c), "text");
		if (c == 0) {
			ytm_text(doc, col, t->title, sizeof(t->title));
			continue;
		}
		int runs = col >= 0 ? json_get(doc, col, "runs") : -1;
		int n = json_len(doc, runs);
		for (int r = 0; r < n; r++) {
			int run = json_at(doc, runs, r);
			char text[256] = "", pt[64], bid[YTM_ID_MAX];
			json_obj_str(doc, run, "text", text, sizeof(text));
			if (browse_target(doc, run, pt, sizeof(pt), bid, sizeof(bid))) {
				if (strstr(pt, "ARTIST") && !t->artist[0]) {
					snprintf(t->artist, sizeof(t->artist), "%s", text);
				} else if (strstr(pt, "ALBUM") && !t->album[0]) {
					snprintf(t->album, sizeof(t->album), "%s", text);
					snprintf(t->album_id, sizeof(t->album_id), "%s", bid);
				}
			} else if (!t->duration) {
				t->duration = ytm_duration(text);
			}
		}
		// Songs uploaded as plain videos name the artist without a link: the
		// first run of the second column is the best guess.
		if (c == 1 && !t->artist[0] && n > 0) {
			char text[256] = "";
			json_obj_str(doc, json_at(doc, runs, 0), "text", text, sizeof(text));
			if (!ytm_duration(text) && strcmp(text, "Song") != 0 && strcmp(text, "Video") != 0) {
				snprintf(t->artist, sizeof(t->artist), "%s", text);
			}
		}
	}

	if (!t->duration) {
		int fixed = json_get(doc, item, "fixedColumns");
		if (fixed >= 0) {
			char text[32];
			int col = ytm_find_in(doc, fixed, fixed, "text");
			ytm_text(doc, col, text, sizeof(text));
			t->duration = ytm_duration(text);
		}
	}

	int index = json_get(doc, item, "index");
	if (index >= 0) {
		char num[16];
		ytm_text(doc, index, num, sizeof(num));
		t->track_number = atoi(num);
	}

	int thumb = json_get(doc, item, "thumbnail");
	if (thumb >= 0) {
		ytm_cover(doc, thumb, t->cover, sizeof(t->cover));
	}
	if (sink->album_title) {
		if (!t->album[0]) {
			snprintf(t->album, sizeof(t->album), "%s", sink->album_title);
		}
		if (!t->album_id[0] && sink->album_id) {
			snprintf(t->album_id, sizeof(t->album_id), "%s", sink->album_id);
		}
		if (!t->artist[0] && sink->album_artist) {
			snprintf(t->artist, sizeof(t->artist), "%s", sink->album_artist);
		}
		if (!t->cover[0] && sink->album_cover) {
			snprintf(t->cover, sizeof(t->cover), "%s", sink->album_cover);
		}
	}
	if (!t->cover[0]) {
		snprintf(t->cover, sizeof(t->cover), "https://i.ytimg.com/vi/%s/hqdefault.jpg", video_id);
	}
	if (!t->track_number) {
		t->track_number = sink->count + 1;
	}
	sink->count++;
	return true;
}

typedef struct {
	ytm_album_t *out;
	int max;
	int count;
} album_sink_t;

// Albums come as list rows (search) or as cards (artist page, new releases).
static bool album_from_item(const json_doc_t *doc, int item, void *user) {
	album_sink_t *sink = user;
	if (sink->count >= sink->max) {
		return false;
	}
	char pt[64], bid[YTM_ID_MAX];
	int nav = json_get(doc, item, "navigationEndpoint");
	if (nav < 0 || !browse_target(doc, nav, pt, sizeof(pt), bid, sizeof(bid)) || !strstr(pt, "ALBUM")) {
		return true;
	}
	ytm_album_t *a = &sink->out[sink->count];
	memset(a, 0, sizeof(*a));
	snprintf(a->id_text, sizeof(a->id_text), "%s", bid);
	a->id = ytm_id_for(bid);
	ytm_album_actions(doc, item, a);

	int title = json_get(doc, item, "title");
	if (title >= 0) {
		ytm_text(doc, title, a->title, sizeof(a->title)); // a card
	}
	int flex = json_get(doc, item, "flexColumns");
	if (!a->title[0] && flex >= 0) {
		ytm_text(doc, ytm_find_in(doc, json_at(doc, flex, 0), json_at(doc, flex, 0), "text"), a->title,
				sizeof(a->title));
	}

	// The subtitle: "Album • Artist • 2023" in one order or another.
	int sub = json_get(doc, item, "subtitle");
	if (sub < 0 && flex >= 0) {
		sub = ytm_find_in(doc, json_at(doc, flex, 1), json_at(doc, flex, 1), "text");
	}
	int runs = sub >= 0 ? json_get(doc, sub, "runs") : -1;
	for (int r = 0; r < json_len(doc, runs); r++) {
		int run = json_at(doc, runs, r);
		char text[200] = "", rpt[64], rid[YTM_ID_MAX];
		json_obj_str(doc, run, "text", text, sizeof(text));
		if (browse_target(doc, run, rpt, sizeof(rpt), rid, sizeof(rid)) && strstr(rpt, "ARTIST")) {
			if (!a->artist[0]) {
				snprintf(a->artist, sizeof(a->artist), "%s", text);
			}
		} else if (strlen(text) == 4 && isdigit((unsigned char)text[0]) && isdigit((unsigned char)text[3])) {
			snprintf(a->released, sizeof(a->released), "%s", text);
		}
	}
	int thumb = json_get(doc, item, "thumbnailRenderer");
	if (thumb < 0) {
		thumb = json_get(doc, item, "thumbnail");
	}
	if (thumb >= 0) {
		ytm_cover(doc, thumb, a->cover, sizeof(a->cover));
	}
	// Albums show up more than once on an artist page (albums and singles
	// shelves, "fans might also like"...): keep the first.
	for (int i = 0; i < sink->count; i++) {
		if (strcmp(sink->out[i].id_text, a->id_text) == 0) {
			return true;
		}
	}
	sink->count++;
	return true;
}

typedef struct {
	ytm_artist_t *out;
	int max;
	int count;
} artist_sink_t;

static bool artist_from_item(const json_doc_t *doc, int item, void *user) {
	artist_sink_t *sink = user;
	if (sink->count >= sink->max) {
		return false;
	}
	char pt[64], bid[YTM_ID_MAX];
	int nav = json_get(doc, item, "navigationEndpoint");
	if (nav < 0 || !browse_target(doc, nav, pt, sizeof(pt), bid, sizeof(bid)) || !strstr(pt, "ARTIST")) {
		return true;
	}
	ytm_artist_t *a = &sink->out[sink->count];
	memset(a, 0, sizeof(*a));
	a->id = ytm_id_for(bid);
	int flex = json_get(doc, item, "flexColumns");
	if (flex >= 0) {
		ytm_text(doc, ytm_find_in(doc, json_at(doc, flex, 0), json_at(doc, flex, 0), "text"), a->name, sizeof(a->name));
	} else {
		ytm_text(doc, json_get(doc, item, "title"), a->name, sizeof(a->name));
	}
	int thumb = json_get(doc, item, "thumbnail");
	if (thumb < 0) {
		thumb = json_get(doc, item, "thumbnailRenderer");
	}
	if (thumb >= 0) {
		ytm_cover(doc, thumb, a->image, sizeof(a->image));
	}
	sink->count++;
	return true;
}

typedef struct {
	ytm_playlist_t *out;
	int max;
	int count;
} playlist_sink_t;

// The first separator YouTube Music writes between parts of a byline: " • " on
// the phone clients, " · " on some web answers. Returns the length of the text
// before it and leaves `rest` just past it (NULL when there is none).
static size_t byline_break(const char *line, const char **rest) {
	if (rest) {
		*rest = NULL;
	}
	const char *bullet = strstr(line, " \xE2\x80\xA2 ");
	const char *dot = strstr(line, " \xC2\xB7 ");
	const char *sep = !bullet ? dot : (!dot || bullet < dot ? bullet : dot);
	if (!sep) {
		return strlen(line);
	}
	const char *end = strchr(sep + 1, ' '); // the space that closes the separator
	if (rest) {
		*rest = end ? end + 1 : NULL;
	}
	return (size_t)(sep - line);
}

// The name part of a byline: the artist is what comes before the first
// separator. Album, views and likes sit after it and are not a name.
static void name_before(const char *line, char *out, size_t size) {
	size_t n = byline_break(line, NULL);
	if (n >= size) {
		n = size - 1;
	}
	memcpy(out, line, n);
	out[n] = '\0';
	while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) {
		out[--n] = '\0';
	}
}

// The owner and the song count of a playlist row: "YouTube Music • 36 songs",
// and the same line prefixed by the item kind ("Playlist • ..."). The kind is
// not an owner; a number is the count, whether or not the row names it.
static void owner_and_count(const char *line, char *owner, size_t size, int *count) {
	owner[0] = '\0';
	*count = 0;
	bool named = false;
	for (const char *p = line; p && *p;) {
		const char *rest = NULL;
		size_t n = byline_break(p, &rest);
		char part[200];
		if (n >= sizeof(part)) {
			n = sizeof(part) - 1;
		}
		memcpy(part, p, n);
		part[n] = '\0';
		while (n > 0 && (part[n - 1] == ' ' || part[n - 1] == '\t')) {
			part[--n] = '\0';
		}
		if (part[0] && isdigit((unsigned char)part[0])) {
			if (*count == 0) {
				*count = atoi(part);
			}
		} else if (part[0] && !named && strcmp(part, "Playlist") != 0 && strcmp(part, "Album") != 0 &&
				   strcmp(part, "Song") != 0 && strcmp(part, "Video") != 0) {
			snprintf(owner, size, "%.*s", (int)size - 1, part);
			named = true;
		}
		p = rest;
	}
}

static bool playlist_from_item(const json_doc_t *doc, int item, void *user) {
	playlist_sink_t *sink = user;
	if (sink->count >= sink->max) {
		return false;
	}
	char pt[64], bid[YTM_ID_MAX];
	int nav = json_get(doc, item, "navigationEndpoint");
	if (nav < 0 || !browse_target(doc, nav, pt, sizeof(pt), bid, sizeof(bid)) || !strstr(pt, "PLAYLIST")) {
		return true;
	}
	ytm_playlist_t *p = &sink->out[sink->count];
	memset(p, 0, sizeof(*p));
	snprintf(p->id, sizeof(p->id), "%s", bid); // keeps the "VL" prefix: it is what browse wants
	ytm_playlist_actions(doc, item, p);
	int title = json_get(doc, item, "title");
	if (title >= 0) {
		ytm_text(doc, title, p->name, sizeof(p->name)); // a card
	} else {
		int flex = json_get(doc, item, "flexColumns");
		if (flex >= 0 && json_len(doc, flex) > 0) {
			ytm_text(doc, ytm_find_in(doc, json_at(doc, flex, 0), json_at(doc, flex, 0), "text"), p->name,
					sizeof(p->name));
		}
	}
	int sub = json_get(doc, item, "subtitle");
	if (sub >= 0) {
		ytm_text(doc, sub, p->owner, sizeof(p->owner)); // a card
	} else {
		// A search row: "YouTube Music • 36 songs" in the second column. The
		// owner is the named part; the count is the number, when the row states
		// one at all.
		int flex = json_get(doc, item, "flexColumns");
		if (flex >= 0 && json_len(doc, flex) > 1) {
			char line[300] = "";
			ytm_text(doc, ytm_find_in(doc, json_at(doc, flex, 1), json_at(doc, flex, 1), "text"), line,
					sizeof(line));
			owner_and_count(line, p->owner, sizeof(p->owner), &p->track_count);
		}
	}
	int thumb = json_get(doc, item, "thumbnailRenderer");
	if (thumb < 0) {
		thumb = json_get(doc, item, "thumbnail"); // a search row's musicThumbnailRenderer
	}
	if (thumb >= 0) {
		ytm_cover(doc, thumb, p->image, sizeof(p->image));
	}
	sink->count++;
	return true;
}

// ---------------------------------------------------------------------------
// search
// ---------------------------------------------------------------------------

// The filter parameters music.youtube.com itself puts on its result chips
// (read off a live answer, November 2026).
#define PARAMS_SONGS "EgWKAQIIAWoKEAQQBRAVEAoQEQ=="
#define PARAMS_ALBUMS "EgWKAQIYAWoKEAQQBRAVEAoQEQ=="
#define PARAMS_ARTISTS "EgWKAQIgAWoKEAQQBRAVEAoQEQ=="
// "Featured playlists", the curated ones. Community playlists are a different
// chip and are not offered.
#define PARAMS_PLAYLISTS "EgeKAQQoADgBahIQBRAJEAMQChAEEBUQEBAOEBE="
#define PARAMS_NONE ""

// Runs a filtered search, or its next page. *text and *doc to free on true.
static bool search_call(const char *query, const char *params, int offset, char **text, json_doc_t *doc,
						bool *no_more) {
	*no_more = false;
	char owner[300];
	snprintf(owner, sizeof(owner), "search|%s|%.200s", params, query);
	if (offset > 0) {
		if (!continue_call("search", owner, text, doc, false)) {
			*no_more = true;
			return false;
		}
	} else {
		char q[600], fields[800];
		json_escape(query, q, sizeof(q));
		if (params[0]) {
			snprintf(fields, sizeof(fields), "\"query\":\"%s\",\"params\":\"%s\"", q, params);
		} else {
			snprintf(fields, sizeof(fields), "\"query\":\"%s\"", q);
		}
		if (!web_call("search", NULL, fields, text, doc, false, NULL)) {
			return false;
		}
	}
	remember_continuation(doc, owner);
	return true;
}

int ytm_search_tracks(const char *query, int offset, ytm_track_t *out, int max) {
	clear_error();
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!search_call(query, PARAMS_SONGS, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	track_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", track_from_item, &sink);
	json_free(&doc);
	free(text);

	// Where YouTube Music has no song catalogue (or the filter changed name
	// again) the Songs filter answers "No results". The unfiltered search
	// still lists songs and videos: better those than nothing.
	if (sink.count == 0 && offset == 0) {
		if (!search_call(query, PARAMS_NONE, 0, &text, &doc, &no_more)) {
			return 0;
		}
		for_each_renderer(&doc, "musicResponsiveListItemRenderer", track_from_item, &sink);
		json_free(&doc);
		free(text);
		cont_token[0] = '\0'; // the unfiltered answer pages differently: one page only
	}
	return sink.count;
}

int ytm_search_albums(const char *query, int offset, ytm_album_t *out, int max) {
	clear_error();
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!search_call(query, PARAMS_ALBUMS, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	album_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", album_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

int ytm_search_artists(const char *query, int offset, ytm_artist_t *out, int max) {
	clear_error();
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!search_call(query, PARAMS_ARTISTS, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	artist_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", artist_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

int ytm_search_playlists(const char *query, int offset, ytm_playlist_t *out, int max) {
	clear_error();
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!search_call(query, PARAMS_PLAYLISTS, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	playlist_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", playlist_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

// ---------------------------------------------------------------------------
// browse
// ---------------------------------------------------------------------------

static bool browse_call(const char *browse_id, bool account, int offset, char **text, json_doc_t *doc, bool *no_more) {
	*no_more = false;
	char owner[300];
	snprintf(owner, sizeof(owner), "browse|%.250s", browse_id);
	if (offset > 0) {
		if (!continue_call("browse", owner, text, doc, account)) {
			*no_more = !ytm_last_error()[0];
			return false;
		}
	} else {
		char id[200], fields[300];
		json_escape(browse_id, id, sizeof(id));
		snprintf(fields, sizeof(fields), "\"browseId\":\"%s\"", id);
		if (!web_call("browse", NULL, fields, text, doc, account, NULL)) {
			return false;
		}
	}
	remember_continuation(doc, owner);
	return true;
}

// A known empty collection is different from a nonempty response in a
// layout we didn't decode. Apply this to cookie validation as well as lists.
static int web_account_count(const json_doc_t *doc, int count) {
	if (count > 0) {
		return count;
	}
	int root = json_root(doc);
	static const char *const shapes[] = {"musicPlaylistShelfRenderer", "musicShelfRenderer", "gridRenderer",
		"musicShelfContinuation", "musicPlaylistShelfContinuation", "gridContinuation", "appendContinuationItemsAction"};
	for (size_t i = 0; i < sizeof(shapes) / sizeof(*shapes); i++) {
		int obj = ytm_find_in(doc, root, root, shapes[i]);
		int rows = json_get(doc, obj, "contents");
		if (rows < 0) {
			rows = json_get(doc, obj, "items");
		}
		if (rows < 0) {
			rows = json_get(doc, obj, "continuationItems");
		}
		if (rows >= 0 && doc->toks[rows].type == JSON_ARRAY && json_len(doc, rows) == 0) {
			return 0;
		}
	}
	ytm_set_error("%s", tr("ytm_unreadable_reply"));
	return -1;
}

bool ytm_probe_cookie(const ytm_auth_t *cookie) {
	char *text;
	json_doc_t doc;
	clear_error();
	if (!web_call("browse", NULL, "\"browseId\":\"VLLM\"", &text, &doc, true, cookie)) {
		return false;
	}
	ytm_track_t track;
	track_sink_t sink = {.out = &track, .max = 1};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", track_from_item, &sink);
	bool valid = web_account_count(&doc, sink.count) >= 0;
	json_free(&doc);
	free(text);
	return valid;
}

static int web_album_tracks(bool account, const char *album_id, int offset, ytm_track_t *out, int max) {
	clear_error();
	if (!album_id || !album_id[0]) {
		ytm_set_error("%s", tr("ytm_album_without_id"));
		return -1;
	}
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!browse_call(album_id, account, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}

	// The header: title, artist, cover. Its renderer has had several names.
	char title[YTM_TITLE_MAX] = "", artist[YTM_NAME_MAX] = "", cover[YTM_COVER_MAX] = "";
	int root = json_root(&doc);
	const char *headers[] = {"musicResponsiveHeaderRenderer", "musicDetailHeaderRenderer"};
	for (size_t h = 0; h < 2 && !title[0]; h++) {
		int hdr = ytm_find_in(&doc, root, root, headers[h]);
		if (hdr < 0) {
			continue;
		}
		ytm_text(&doc, json_get(&doc, hdr, "title"), title, sizeof(title));
		int strap = json_get(&doc, hdr, "straplineTextOne");
		if (strap < 0) {
			strap = json_get(&doc, hdr, "subtitle");
		}
		int runs = strap >= 0 ? json_get(&doc, strap, "runs") : -1;
		for (int r = 0; r < json_len(&doc, runs) && !artist[0]; r++) {
			int run = json_at(&doc, runs, r);
			char pt[64], bid[YTM_ID_MAX];
			if (browse_target(&doc, run, pt, sizeof(pt), bid, sizeof(bid)) && strstr(pt, "ARTIST")) {
				json_obj_str(&doc, run, "text", artist, sizeof(artist));
			}
		}
		if (!artist[0] && strap >= 0) {
			ytm_text(&doc, strap, artist, sizeof(artist));
		}
		ytm_cover(&doc, hdr, cover, sizeof(cover));
	}

	track_sink_t sink = {.out = out,
						 .max = max,
						 .album_title = title[0] ? title : NULL,
						 .album_id = album_id,
						 .album_artist = artist[0] ? artist : NULL,
						 .album_cover = cover[0] ? cover : NULL};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", track_from_item, &sink);
	for (int i = 0; i < sink.count; i++) {
		out[i].track_number = offset + i + 1;
	}
	if (account) {
		sink.count = web_account_count(&doc, sink.count);
	}
	json_free(&doc);
	free(text);
	return sink.count;
}

int ytm_album_tracks(const char *album_id, int offset, ytm_track_t *out, int max) {
	return web_album_tracks(false, album_id, offset, out, max);
}

int ytm_artist_albums(long artist_id, int offset, ytm_album_t *out, int max) {
	clear_error();
	if (offset > 0) {
		return 0; // the artist page is one answer
	}
	char channel[YTM_ID_MAX];
	if (!ytm_key_for(artist_id, channel, sizeof(channel))) {
		ytm_set_error("%s", tr("ytm_cannot_reach_ytm"));
		return -1;
	}
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!browse_call(channel, false, 0, &text, &doc, &no_more)) {
		return -1;
	}
	album_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicTwoRowItemRenderer", album_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

static int tracks_of_browse(const char *browse_id, int offset, ytm_track_t *out, int max) {
	char *text;
	json_doc_t doc;
	bool no_more;
	bool account = !strcmp(browse_id, "VLLM");
	if (!browse_call(browse_id, account, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	track_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicResponsiveListItemRenderer", track_from_item, &sink);
	for (int i = 0; i < sink.count; i++) {
		out[i].track_number = offset + i + 1;
	}
	if (account) {
		sink.count = web_account_count(&doc, sink.count);
	}
	json_free(&doc);
	free(text);
	return sink.count;
}

static bool need_login(void) {
	if (ytm_logged_in()) {
		return false;
	}
	ytm_set_error("%s", tr("ytm_not_signed_in"));
	return true;
}

static int tv_list(const char *id, int offset, int max, ytm_tv_list_t list) {
	if (!id || !*id) {
		ytm_set_error("%s", tr("ytm_album_without_id"));
		return -1;
	}
	char owner[300];
	snprintf(owner, sizeof(owner), "tv|%.250s", id);
	if (offset && (!cont_token[0] || strcmp(owner, cont_owner))) {
		return 0;
	}
	int count = ytm_tv_read(id, hl, region(), offset, max, list, cont_token);
	if (count >= 0) {
		snprintf(cont_owner, sizeof(cont_owner), "%s", owner);
	}
	return count;
}

int ytm_library_album_tracks(const char *id, int offset, ytm_track_t *out, int max) {
	clear_error();
	if (need_login()) {
		return -1;
	}
	if (ytm_oauth_logged_in()) {
		return tv_list(id, offset, max, (ytm_tv_list_t){.tracks = out});
	}
	return web_album_tracks(true, id, offset, out, max);
}

static int playlist_tracks(bool from_library, const char *playlist_id, int offset, ytm_track_t *out, int max) {
	clear_error();
	if (!playlist_id || !playlist_id[0]) {
		ytm_set_error("%s", tr("ytm_playlist_without_id"));
		return -1;
	}
	char id[YTM_ID_MAX + 4];
	snprintf(id, sizeof(id), "VL%s", ytm_bare_playlist(playlist_id));
	// Search and My Playlists share the same ID format. Only Liked Songs
	// identifies an account list by ID alone.
	if (from_library || !strcmp(id, "VLLM")) {
		if (need_login()) {
			return -1;
		}
		if (ytm_oauth_logged_in()) {
			return tv_list(id, offset, max, (ytm_tv_list_t){.tracks = out});
		}
	}
	return tracks_of_browse(id, offset, out, max);
}

int ytm_playlist_tracks(const char *id, int offset, ytm_track_t *out, int max) {
	return playlist_tracks(false, id, offset, out, max);
}

int ytm_library_playlist_tracks(const char *id, int offset, ytm_track_t *out, int max) {
	return playlist_tracks(true, id, offset, out, max);
}

int ytm_favorite_tracks(int offset, ytm_track_t *out, int max) {
	return ytm_library_playlist_tracks("VLLM", offset, out, max);
}

int ytm_favorite_albums(int offset, ytm_album_t *out, int max) {
	clear_error();
	if (need_login()) {
		return -1;
	}
	if (ytm_oauth_logged_in()) {
		return tv_list("FEmusic_liked_albums", offset, max, (ytm_tv_list_t){.albums = out});
	}
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!browse_call("FEmusic_liked_albums", true, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	album_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicTwoRowItemRenderer", album_from_item, &sink);
	sink.count = web_account_count(&doc, sink.count);
	json_free(&doc);
	free(text);
	return sink.count;
}

int ytm_user_playlists(int offset, ytm_playlist_t *out, int max) {
	clear_error();
	if (need_login()) {
		return -1;
	}
	if (ytm_oauth_logged_in()) {
		return tv_list("FEmusic_liked_playlists", offset, max, (ytm_tv_list_t){.playlists = out});
	}
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!browse_call("FEmusic_liked_playlists", true, offset, &text, &doc, &no_more)) {
		return no_more ? 0 : -1;
	}
	playlist_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicTwoRowItemRenderer", playlist_from_item, &sink);
	sink.count = web_account_count(&doc, sink.count);
	json_free(&doc);
	free(text);
	return sink.count;
}

// "new" is the new-releases grid; the other two showcases have no album-shaped
// equivalent without an account, so they answer nothing and the page drops
// their rows.
int ytm_featured_albums(const char *type, int offset, ytm_album_t *out, int max) {
	clear_error();
	if (!type || strcmp(type, "new") != 0) {
		return 0;
	}
	char *text;
	json_doc_t doc;
	bool no_more;
	if (!browse_call("FEmusic_new_releases_albums", false, offset, &text, &doc, &no_more) &&
		(no_more || offset > 0 || !browse_call("FEmusic_new_releases", false, 0, &text, &doc, &no_more))) {
		return 0; // the page drops the row rather than showing an error
	}
	album_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "musicTwoRowItemRenderer", album_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

// ---------------------------------------------------------------------------
// the mix: what to play after one song
//
// One request to the same `next` endpoint the watch page uses, with the seed
// song as a radio playlist of its own ("RDAMVM" + video id). The answer is the
// queue panel the phone client draws, so its rows are read from
// playlistPanelVideoRenderer rather than the list renderers above.
// ---------------------------------------------------------------------------

typedef struct {
	ytm_track_t *out;
	int max;
	int count;
} mix_sink_t;

static bool mix_from_item(const json_doc_t *doc, int item, void *user) {
	mix_sink_t *sink = user;
	if (sink->count >= sink->max) {
		return false;
	}
	char video_id[24] = "";
	find_str(doc, item, "videoId", video_id, sizeof(video_id));
	if (!video_id[0]) {
		return true; // a header row, not a song
	}
	ytm_track_t *t = &sink->out[sink->count];
	memset(t, 0, sizeof(*t));
	t->id = ytm_id_for(video_id);
	t->streamable = true;
	t->sample_rate = 44100;
	t->bit_depth = 16;
	ytm_text(doc, json_get(doc, item, "title"), t->title, sizeof(t->title));
	if (!t->title[0]) {
		return true;
	}
	// "Artist • Album • 2020" (or "Artist • 1.2B views"): only the first part
	// is the artist.
	char byline[400] = "";
	int line = json_get(doc, item, "longBylineText");
	if (line < 0) {
		line = json_get(doc, item, "shortBylineText");
	}
	if (line >= 0) {
		ytm_text(doc, line, byline, sizeof(byline));
		name_before(byline, t->artist, sizeof(t->artist));
	}
	char length[32] = "";
	ytm_text(doc, json_get(doc, item, "lengthText"), length, sizeof(length));
	t->duration = ytm_duration(length);
	int thumb = json_get(doc, item, "thumbnail");
	if (thumb >= 0) {
		ytm_cover(doc, thumb, t->cover, sizeof(t->cover));
	}
	if (!t->cover[0]) {
		snprintf(t->cover, sizeof(t->cover), "https://i.ytimg.com/vi/%s/hqdefault.jpg", video_id);
	}
	t->track_number = sink->count + 1;
	sink->count++;
	return true;
}

int ytm_start_mix(long track_id, ytm_track_t *out, int max) {
	clear_error();
	char video_id[YTM_ID_MAX];
	if (!ytm_key_for(track_id, video_id, sizeof(video_id))) {
		ytm_set_error("%s", tr("ytm_track_without_id"));
		return -1;
	}
	// What YouTube Music's own client sends: the seed song, a radio playlist
	// named after it, and the audio-only tuner setting.
	char fields[600];
	snprintf(fields, sizeof(fields),
			 "\"videoId\":\"%s\",\"playlistId\":\"RDAMVM%s\",\"params\":\"wAEB\","
			 "\"enablePersistentPlaylistPanel\":true,\"isAudioOnly\":true,"
			 "\"tunerSettingValue\":\"AUTOMIX_SETTING_NORMAL\"",
			 video_id, video_id);
	char *text;
	json_doc_t doc;
	if (!web_call("next", NULL, fields, &text, &doc, false, NULL)) {
		return -1;
	}
	mix_sink_t sink = {.out = out, .max = max};
	for_each_renderer(&doc, "playlistPanelVideoRenderer", mix_from_item, &sink);
	json_free(&doc);
	free(text);
	return sink.count;
}

// ---------------------------------------------------------------------------
// the stream
// ---------------------------------------------------------------------------

typedef struct {
	const char *name;
	const char *context; // the "client" object
	const char *agent;
} player_client_t;

static const player_client_t PLAYER_CLIENTS[] = {
	{"visionos",
	 "{\"clientName\":\"VISIONOS\",\"clientVersion\":\"1.03\",\"deviceMake\":\"Apple\",\"deviceModel\":"
	 "\"RealityDevice17,1\",\"osName\":\"visionOS\",\"osVersion\":\"26.6.1\"",
	 "com.google.visionosyoutube/1.03 (RealityDevice17,1; U; CPU visionOS 26_6_1 like Mac OS X; en_US) gzip"},
	{"visionos_102",
	 "{\"clientName\":\"VISIONOS\",\"clientVersion\":\"1.02\",\"deviceMake\":\"Apple\",\"deviceModel\":"
	 "\"RealityDevice14,1\",\"osName\":\"visionOS\",\"osVersion\":\"26.6.1\"",
	 "com.google.visionosyoutube/1.02 (RealityDevice14,1; U; CPU visionOS 26_6_1 like Mac OS X; en_US) gzip"},
	{"android_music",
	 "{\"clientName\":\"ANDROID_MUSIC\",\"clientVersion\":\"7.12.52\",\"deviceMake\":\"Google\",\"deviceModel\":"
	 "\"Pixel 8\",\"osName\":\"Android\",\"osVersion\":\"14\"",
	 "com.google.android.apps.youtube.music/7.12.52 (Linux; U; Android 14) gzip"},
	{"android_vr",
	 "{\"clientName\":\"ANDROID_VR\",\"clientVersion\":\"1.64.34\",\"deviceMake\":\"Pico\",\"deviceModel\":"
	 "\"A8110\",\"osName\":\"Android\",\"osVersion\":\"10\",\"androidSdkVersion\":29",
	 "com.google.android.apps.youtube.vr.pico/1.64.34 (Linux; U; Android 10; en_US; A8110 Build/5.13.7)"},
	{"android_vr_old",
	 "{\"clientName\":\"ANDROID_VR\",\"clientVersion\":\"1.62.27\",\"deviceMake\":\"Oculus\",\"deviceModel\":"
	 "\"Quest 3\",\"osName\":\"Android\",\"osVersion\":\"12L\",\"androidSdkVersion\":32",
	 "com.google.android.apps.youtube.vr.oculus/1.62.27 (Linux; U; Android 12L; eureka-user "
	 "Build/SQ3A.220605.009.A1) gzip"},
};

// Asks one client. True with `out` filled when an itag 251 or 140 with a plain URL
// came back. `reason` gets YouTube's own words when it refused.
static bool try_player(const player_client_t *c, const char *video_id, ytm_stream_t *out, char *reason,
					   size_t reason_size) {
	char visitor[256];
	current_visitor(visitor, sizeof(visitor));
	char body[1400];
	snprintf(body, sizeof(body),
			 "{\"context\":{\"client\":%s,\"visitorData\":\"%s\",\"hl\":\"%s\",\"gl\":\"%s\"}},\"videoId\":\"%s\","
			 "\"contentCheckOk\":true,\"racyCheckOk\":true}",
			 c->context, visitor, hl, region(), video_id);
	char headers[700];
	snprintf(headers, sizeof(headers), "User-Agent: %s\r\nX-Goog-Api-Format-Version: 2\r\n%s%s%s", c->agent,
			 visitor[0] ? "X-Goog-Visitor-Id: " : "", visitor, visitor[0] ? "\r\n" : "");

	http_req_t req = {0};
	req.method = "POST";
	req.body = body;
	req.content_type = "application/json";
	req.extra_headers = headers;
	req.want_error_body = true;
	char *text = NULL;
	size_t len = 0;
	int status = 0;
	if (!http_request(YTM_PLAYER_API, &req, &text, &len, YTM_BODY_LIMIT, YTM_TIMEOUT_SECS, &status) || !text) {
		free(text);
		snprintf(reason, reason_size, "%s", tr("ytm_cannot_reach_ytm"));
		return false;
	}

	bool found = false;
	json_doc_t doc;
	// Each attempt starts clean: a failed client's URLs must not linger into
	// the answer of the one that works.
	out->play_url[0] = '\0';
	out->watch_url[0] = '\0';
	if (json_parse(text, &doc)) {
		int root = json_root(&doc);
		// The length the service states for the track. Kept here because the
		// list row a track was picked from does not always carry one, and a
		// track playing from a file that is still being written needs it for
		// the clock and the bar (see ytmcache_duration_secs).
		int vd = json_get(&doc, root, "videoDetails");
		if (vd >= 0) {
			out->duration_secs = (int)json_obj_long(&doc, vd, "lengthSeconds", 0);
		}
		// Where to report the play once it starts (ytmstats.c). Absent for
		// some clients; then the track simply goes unreported.
		int play = json_path(&doc, root, "playbackTracking.videostatsPlaybackUrl.baseUrl");
		if (play >= 0) {
			json_str(&doc, play, out->play_url, sizeof(out->play_url));
		}
		int watch = json_path(&doc, root, "playbackTracking.videostatsWatchtimeUrl.baseUrl");
		if (watch >= 0) {
			json_str(&doc, watch, out->watch_url, sizeof(out->watch_url));
		}
		char state[32] = "";
		int ps = json_get(&doc, root, "playabilityStatus");
		json_obj_str(&doc, ps, "status", state, sizeof(state));
		if (strcmp(state, "OK") != 0) {
			char why[200] = "";
			json_obj_str(&doc, ps, "reason", why, sizeof(why));
			snprintf(reason, reason_size, "%s", why[0] ? why : state);
		}
		// The chosen stream first, the other one when this track lacks it.
		int formats = json_path(&doc, root, "streamingData.adaptiveFormats");
		int wanted[2] = {251, 140};
		if (quality == YTM_QUALITY_AAC128) {
			wanted[0] = 140;
			wanted[1] = 251;
		}
		for (int w = 0; w < 2 && !found; w++) {
			for (int i = 0; i < json_len(&doc, formats) && !found; i++) {
				int f = json_at(&doc, formats, i);
				if (json_obj_long(&doc, f, "itag", 0) != wanted[w]) {
					continue;
				}
				if (!json_obj_str(&doc, f, "url", out->url, sizeof(out->url)) || !out->url[0]) {
					continue; // ciphered: not for us
				}
				char cl[24] = "";
				json_obj_str(&doc, f, "contentLength", cl, sizeof(cl));
				out->content_length = strtol(cl, NULL, 10);
				out->kind = YTM_STREAM_FILE;
				if (wanted[w] == 251) {
					snprintf(out->mime, sizeof(out->mime), "audio/opus");
					snprintf(out->codecs, sizeof(out->codecs), "opus");
					out->sample_rate = 48000;
				} else {
					snprintf(out->mime, sizeof(out->mime), "audio/aac");
					snprintf(out->codecs, sizeof(out->codecs), "mp4a.40.2");
					out->sample_rate = (int)json_obj_long(&doc, f, "audioSampleRate", 44100);
				}
				out->bit_depth = 16;
				snprintf(out->user_agent, sizeof(out->user_agent), "%s", c->agent);
				found = true;
			}
		}
		json_free(&doc);
	} else {
		snprintf(reason, reason_size, "%s", tr("ytm_unreadable_reply"));
	}
	free(text);
	return found;
}

bool ytm_track_stream(long track_id, ytm_stream_t *out) {
	clear_error();
	memset(out, 0, sizeof(*out));
	char video_id[YTM_ID_MAX];
	if (!ytm_key_for(track_id, video_id, sizeof(video_id))) {
		ytm_set_error("%s", tr("ytm_track_without_id"));
		return false;
	}

	char reason[200] = "";
	// The configured order: names separated by commas.
	char list[128];
	snprintf(list, sizeof(list), "%s", player_clients);
	char *save = NULL;
	for (char *name = strtok_r(list, ", ", &save); name; name = strtok_r(NULL, ", ", &save)) {
		for (size_t i = 0; i < sizeof(PLAYER_CLIENTS) / sizeof(PLAYER_CLIENTS[0]); i++) {
			if (strcmp(PLAYER_CLIENTS[i].name, name) != 0) {
				continue;
			}
			// Up to three visitor ids per client: some ids land in an A/B test
			// that refuses everything, a new one does not (Morphe does the same).
			for (int attempt = 0; attempt < 3; attempt++) {
				char visitor[8];
				current_visitor(visitor, sizeof(visitor));
				if (!visitor[0]) {
					renew_visitor();
				}
				if (try_player(&PLAYER_CLIENTS[i], video_id, out, reason, sizeof(reason))) {
					printf("ytmusic: %s via %s, %ld bytes\n", video_id, name, out->content_length);
					return true;
				}
				printf("ytmusic: %s refused by %s: %s\n", video_id, name, reason);
				if (!strstr(reason, "bot") && !strstr(reason, "LOGIN")) {
					break; // not a visitor problem: the next client may do better
				}
				renew_visitor();
			}
		}
	}
	ytm_set_error("%s", reason[0] ? reason : tr("ytm_no_track_address"));
	return false;
}

bool ytm_dash_segment_url(const ytm_stream_t *stream, int number, char *out, size_t size) {
	(void)stream;
	(void)number;
	(void)out;
	(void)size;
	return false; // YouTube Music never sends segments here
}

// ---------------------------------------------------------------------------
// covers: the lists already carry finished URLs
// ---------------------------------------------------------------------------

void ytm_cover_url(const char *uuid, int size_px, char *out, size_t out_size) {
	(void)size_px;
	snprintf(out, out_size, "%s", uuid ? uuid : "");
}

int ytm_cover_px(void) { return cover_px; }

// ---------------------------------------------------------------------------
// writing to the account
// ---------------------------------------------------------------------------

static bool simple_action(const char *endpoint, const char *fields, unsigned version) {
	if (!ytm_cookie_logged_in()) {
		ytm_set_error("%s", tr(ytm_oauth_logged_in() ? "ytm_not_supported" : "ytm_not_signed_in"));
		return false;
	}
	char *text;
	json_doc_t doc;
	if (!web_request(endpoint, NULL, fields, &text, &doc, true, NULL, &version)) {
		return false;
	}
	json_free(&doc);
	free(text);
	return true;
}

bool ytm_favorite_set_track(long track_id, bool want, unsigned version) {
	clear_error();
	char vid[YTM_ID_MAX], fields[160];
	if (!ytm_key_for(track_id, vid, sizeof(vid)) || !ytm_valid_id(vid) || fnv31(vid) != track_id) {
		ytm_set_error("%s", tr("ytm_track_without_id"));
		return false;
	}
	if (!ytm_logged_in() || !ytm_session_current(version)) {
		ytm_set_error("%s", tr("ytm_not_signed_in"));
		return false;
	}
	if (ytm_oauth_logged_in()) {
		bool refreshed = false;
		return ytm_tv_like(hl, region(), "videoId", vid, want, version, &refreshed);
	}
	snprintf(fields, sizeof(fields), "\"target\":{\"videoId\":\"%s\"}", vid);
	return simple_action(want ? "like/like" : "like/removelike", fields, version);
}

bool ytm_favorite_add_track(long track_id) { return ytm_favorite_set_track(track_id, true, ytm_session_generation()); }
bool ytm_favorite_remove_track(long track_id) { return ytm_favorite_set_track(track_id, false, ytm_session_generation()); }

int ytm_favorite_track_ids(long *out, int max) {
	clear_error();
	unsigned version = ytm_session_generation();
	if (need_login() || !out || max <= 0) {
		return -1;
	}
	ytm_track_t *tracks = calloc((size_t)max, sizeof(*tracks));
	if (!tracks) {
		ytm_set_error("%s", tr("out_of_memory"));
		return -1;
	}
	int count = 0;
	while (count < max) {
		char previous[YTM_CONT_MAX];
		memcpy(previous, cont_token, sizeof(previous));
		int n = ytm_favorite_tracks(count, tracks + count, max - count);
		if (n < 0 || !ytm_session_current(version)) {
			count = -1;
			break;
		}
		if (ytm_more_pages() && (!n || (count && !strcmp(previous, cont_token)))) {
			ytm_set_error("%s", tr("ytm_unreadable_reply"));
			count = -1;
			break;
		}
		count += n;
		if (!ytm_more_pages()) {
			break;
		}
	}
	// Publish only after all pages have succeeded.
	for (int i = 0; i < count; i++) {
		out[i] = tracks[i].id;
	}
	free(tracks);
	return count;
}

static bool collection_refused(void) {
	ytm_set_error("%s", tr("ytm_change_refused"));
	return false;
}

static bool collection_session(const ytm_collection_favorite_t *action) {
	if (!ytm_session_current(action->generation) || !(action->oauth ? ytm_oauth_logged_in() : ytm_cookie_logged_in())) {
		ytm_set_error("%s", tr("ytm_not_signed_in"));
		return false;
	}
	return true;
}

bool ytm_collection_favorite_prepare(ytm_collection_favorite_t *action) {
	clear_error();
	action->playlist_action = YTM_PLAYLIST_UNCHECKED;
	action->delete_confirmed = false;
	action->target[0] = '\0';
	if (!collection_session(action)) {
		return false;
	}
	if (!action->oauth || !action->playlist || !ytm_can_check_playlist_favorite(action->id)) {
		ytm_set_error("%s", tr("ytm_not_supported"));
		return false;
	}
	return ytm_tv_favorite_target(hl, region(), action, action->target);
}

bool ytm_collection_favorite_set(ytm_collection_favorite_t *action) {
	clear_error();
	if (!collection_session(action)) {
		return false;
	}
	if (!ytm_valid_id(action->id) || action->delete_confirmed || action->playlist_action == YTM_PLAYLIST_OWNED) {
		return collection_refused();
	}
	const char *target = action->target;
	char found[YTM_ID_MAX];
	if (!action->oauth) {
		if (action->want) {
			ytm_set_error("%s", tr("ytm_not_supported"));
			return false;
		}
		// Cookie album menus already provide a write target, not a browse ID.
		if (action->playlist) {
			target = ytm_bare_playlist(target);
		}
	} else if (action->playlist) {
		if (action->playlist_action != YTM_PLAYLIST_FAVORITE || action->owner_only ||
			!ytm_can_check_playlist_favorite(action->id) ||
			!ytm_valid_id(target) || strcmp(target, ytm_bare_playlist(action->id))) {
			return collection_refused();
		}
	} else if (!action->want) {
		if (!ytm_tv_favorite_target(hl, region(), action, found)) {
			return false;
		}
		target = found;
	} else if (!ytm_audio_playlist(target)) {
		return collection_refused();
	}
	if (!ytm_valid_id(target)) {
		return collection_refused();
	}
	if (action->oauth) {
		return ytm_tv_like(hl, region(), "playlistId", target, action->want, action->generation, &action->refreshed);
	}
	char fields[160];
	snprintf(fields, sizeof(fields), "\"target\":{\"playlistId\":\"%s\"}", target);
	return simple_action("like/removelike", fields, action->generation);
}

static bool album_favorite(const char *id, bool want) {
	if (!ytm_valid_id(id)) {
		return collection_refused();
	}
	ytm_collection_favorite_t action = {.generation = ytm_session_generation(), .want = want,
										.oauth = ytm_oauth_logged_in()};
	strcpy(action.id, id);
	strcpy(action.target, id);
	return ytm_collection_favorite_set(&action);
}

bool ytm_favorite_add_album(const char *audio_id) { return album_favorite(audio_id, true); }
bool ytm_favorite_remove_album(const char *library_id) { return album_favorite(library_id, false); }

bool ytm_playlist_delete(const char *playlist_id) {
	clear_error();
	char fields[200];
	snprintf(fields, sizeof(fields), "\"playlistId\":\"%s\"", ytm_bare_playlist(playlist_id));
	return simple_action("playlist/delete", fields, ytm_session_generation());
}

bool ytm_playlist_create(const char *name, char *out_id, size_t out_size) {
	clear_error();
	if (!ytm_cookie_logged_in()) {
		ytm_set_error("%s", tr(ytm_oauth_logged_in() ? "ytm_not_supported" : "ytm_not_signed_in"));
		return false;
	}
	char title[400], fields[600];
	json_escape(name, title, sizeof(title));
	snprintf(fields, sizeof(fields), "\"title\":\"%s\",\"description\":\"\",\"privacyStatus\":\"PRIVATE\"", title);
	char *text;
	json_doc_t doc;
	if (!web_call("playlist/create", NULL, fields, &text, &doc, true, NULL)) {
		return false;
	}
	char id[YTM_ID_MAX] = "";
	json_obj_str(&doc, json_root(&doc), "playlistId", id, sizeof(id));
	json_free(&doc);
	free(text);
	if (!id[0]) {
		ytm_set_error("%s", tr("ytm_change_refused"));
		return false;
	}
	snprintf(out_id, out_size, "VL%s", id);
	return true;
}

bool ytm_playlist_add_track(const char *playlist_id, long track_id) {
	clear_error();
	char vid[YTM_ID_MAX], fields[300];
	if (!ytm_key_for(track_id, vid, sizeof(vid))) {
		ytm_set_error("%s", tr("ytm_track_without_id"));
		return false;
	}
	snprintf(fields, sizeof(fields),
			 "\"playlistId\":\"%s\",\"actions\":[{\"action\":\"ACTION_ADD_VIDEO\",\"addedVideoId\":\"%s\"}]",
			 ytm_bare_playlist(playlist_id), vid);
	return simple_action("browse/edit_playlist", fields, ytm_session_generation());
}
