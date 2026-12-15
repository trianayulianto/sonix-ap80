// Exercise the actual request routing, parser, refresh and session file together.
// Only HTTP and the platform are fake. No real account, SD card or clock changes.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/core/json.h"
#include "src/system/net/http.h"
#include "src/system/streaming/streamkeys.h"
#include "src/system/streaming/ytm.h"

const char *config_path(void) { return "./device_config.ini"; }
const char *storage_sd_root(void) { return "."; }
const char *lang_current(void) { return "English"; }
const char *tr(const char *key) { return key; }
const char *config_get(const char *section, const char *key, const char *fallback) {
	assert(!strstr(key, "oauth"));
	return !strcmp(section, "streaming") && !strcmp(key, "keys_file") ? "streaming-keys.ini" : fallback;
}
long config_get_int(const char *section, const char *key, long fallback) {
	(void)section;
	(void)key;
	return fallback;
}

typedef enum { DEVICE, TOKEN, REFRESH, WEB, COOKIE, TV } route_t;
static struct {
	route_t route;
	const char *field;
	int status;
	const char *reply;
} replies[16];
static int sent, queued;
static const char *bearer;
static bool cancel_poll;

static void expect(route_t route, const char *field, int status, const char *reply) {
	if (sent == queued) {
		sent = queued = 0;
	}
	assert(queued < 16);
	replies[queued++] = (typeof(replies[0])){route, field, status, reply};
}

bool __wrap_http_request(const char *url, const http_req_t *req, char **out, size_t *len,
						 size_t limit, int timeout, int *status) {
	(void)limit;
	(void)timeout;
	assert(sent < queued);
	int i = sent++;
	route_t route = replies[i].route;
	const char *headers = req->extra_headers ? req->extra_headers : "";
	assert(!strcmp(req->method, "POST"));
	assert(strstr(req->body, replies[i].field));
	assert(route == WEB || req->no_redirect);
	if (route == DEVICE || route == TOKEN || route == REFRESH) {
		assert(!strcmp(url, route == DEVICE ? "https://oauth2.googleapis.com/device/code" : "https://oauth2.googleapis.com/token"));
		assert(!headers[0] && strstr(req->body, "client_id=unit%2Bid"));
		assert((strstr(req->body, "client_secret=test%26only") != NULL) == (route != DEVICE));
		if (route == TOKEN && cancel_poll) {
			ytm_login_cancel();
		}
		if (route != DEVICE && replies[i].status == 200 && !cancel_poll) {
			bearer = route == TOKEN ? "Authorization: Bearer first\r\n" : "Authorization: Bearer replacement\r\n";
		}
	} else {
		json_doc_t doc;
		assert(json_parse(req->body, &doc));
		json_free(&doc);
		assert(!strncmp(url, "https://music.youtube.com/", strlen("https://music.youtube.com/")));
		assert(strstr(req->body, route == TV ? "TVHTML5" : "WEB_REMIX"));
		assert((strstr(headers, "Cookie:") != NULL) == (route == COOKIE));
		assert((strstr(headers, "SAPISIDHASH") != NULL) == (route == COOKIE));
		assert((strstr(headers, "Authorization: Bearer ") != NULL) == (route == TV));
		if (route == TV) {
			assert(bearer && strstr(headers, bearer));
			assert(strstr(headers, "Cobalt/Version") && strstr(headers, "Origin: https://music.youtube.com\r\n"));
			assert(strstr(headers, "X-Goog-Request-Time: ") && strstr(req->body, "7.20250923.13.00"));
		}
		assert(!strstr(headers, "client_secret"));
	}
	*status = replies[i].status;
	if (!*status) {
		return false;
	}
	*out = strdup(replies[i].reply);
	*len = strlen(*out);
	return true;
}

static void write_file(const char *path, const char *data) {
	FILE *f = fopen(path, "w");
	assert(f && fputs(data, f) >= 0 && !fclose(f));
}

#define CHALLENGE "{\"responseContext\":{\"serviceTrackingParams\":[{\"params\":[{\"key\":\"logged_in\",\"value\":\"0\"}]}]}," \
	"\"contents\":{\"messageRenderer\":{\"signInEndpoint\":{}}}}"
#define CARD(id) "{\"tileRenderer\":{\"contentId\":\"not-a-song\",\"onSelectCommand\":{\"browseEndpoint\":{\"browseId\":\"" id "\"}}," \
	"\"metadata\":{\"tileMetadataRenderer\":{\"title\":{\"runs\":[{\"text\":\"Title\"}]}}}," \
	"\"header\":{\"tileHeaderRenderer\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"cover\"}]}}}}}"
#define GRID(items) "{\"contents\":{\"tvBrowseRenderer\":{\"content\":{\"tvSecondaryNavRenderer\":{\"sections\":[{" \
	"\"tvSecondaryNavSectionRenderer\":{\"tabs\":[{\"tabRenderer\":{\"selected\":false,\"content\":{\"gridRenderer\":{\"items\":[" CARD("hidden") "]}}}}," \
	"{\"tabRenderer\":{\"selected\":true,\"content\":{\"tvSurfaceContentRenderer\":{\"content\":{\"gridRenderer\":{\"items\":[" items "]}}}}}}]}}]}}}}}"
#define SONG(id) "{\"tileRenderer\":{\"contentId\":\"track" id "\",\"header\":{\"trackTileHeaderRenderer\":{\"title\":{\"content\":\"Song " id "\"},\"duration\":{\"simpleText\":\"3:05\"}}}}}"
#define TRACKS(items) "{\"contents\":{\"tvBrowseRenderer\":{\"content\":{\"tvSurfaceContentRenderer\":{\"content\":{\"twoColumnRenderer\":{\"rightColumn\":{\"shelfRenderer\":{\"content\":{\"verticalListRenderer\":{\"items\":[" items "]}}}}}}}}}}}"
#define LIKED "{\"contents\":{\"playlistVideoListRenderer\":{\"contents\":[{\"tileRenderer\":{\"contentId\":\"other\"," \
	"\"onSelectCommand\":{\"watchEndpoint\":{\"videoId\":\"track01\"}},\"metadata\":{\"tileMetadataRenderer\":{\"title\":{\"simpleText\":\"Liked\"}}}," \
	"\"header\":{\"tileHeaderRenderer\":{\"thumbnailOverlays\":[{\"thumbnailOverlayTimeStatusRenderer\":{\"text\":{\"simpleText\":\"1:02:03\"}}}]}}}}]}}}"
#define PUBLIC_RELEASE "{\"responseContext\":{\"serviceTrackingParams\":[{\"params\":[{\"key\":\"yt_li\",\"value\":\"0\"}]}]}," \
	"\"musicTwoRowItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"MPRE1\",\"pageType\":\"MUSIC_PAGE_TYPE_ALBUM\"}},\"title\":{\"simpleText\":\"New album\"}}}"
#define EMPTY "{\"contents\":{\"playlistVideoListRenderer\":{\"contents\":[]}}}"
#define NEW_TOKEN "{\"access_token\":\"replacement\",\"expires_in\":3600}"
#define SESSION "ytmusic_session.ini"

static void login(void) {
	ytm_login_t login;
	expect(DEVICE, "scope=", 200, "{\"device_code\":\"old\",\"user_code\":\"TEST\"}");
	assert(ytm_login_begin(&login));
	ytm_login_cancel();
	assert(ytm_login_poll(&login) == YTM_LOGIN_EXPIRED);
	expect(DEVICE, "scope=", 200, "{\"device_code\":\"old\",\"user_code\":\"TEST\"}");
	assert(ytm_login_begin(&login));
	cancel_poll = true;
	expect(TOKEN, "device_code=old", 200, "{\"access_token\":\"late\",\"refresh_token\":\"late\"}");
	assert(ytm_login_poll(&login) == YTM_LOGIN_EXPIRED && !ytm_logged_in());
	cancel_poll = false;
	expect(DEVICE, "scope=", 200, "{\"device_code\":\"abc\",\"user_code\":\"TEST\",\"interval\":3,\"expires_in\":90}");
	assert(ytm_login_begin(&login));
	assert(!strcmp(login.user_code, "TEST") && login.interval_secs == 3 && login.expires_secs == 90);
	expect(TOKEN, "device_code=abc", 400, "{\"error\":\"authorization_pending\"}");
	assert(ytm_login_poll(&login) == YTM_LOGIN_PENDING);
	expect(TOKEN, "device_code=abc", 400, "{\"error\":\"slow_down\"}");
	assert(ytm_login_poll(&login) == YTM_LOGIN_PENDING && login.interval_secs == 8);
	expect(TOKEN, "device_code=abc", 200, "{\"access_token\":\"first\",\"refresh_token\":\"renew\",\"expires_in\":3600}");
	assert(ytm_login_poll(&login) == YTM_LOGIN_OK && ytm_oauth_logged_in() && !ytm_cookie_logged_in());
	assert(ytm_login_poll(&login) == YTM_LOGIN_EXPIRED);
}

static void library(void) {
	ytm_playlist_t p[4];
	ytm_track_t t[13];
	ytm_album_t a[2];
	expect(TV, "FEmusic_liked_playlists", 200, GRID(CARD("VLLM") "," CARD("VL2") "," CARD("VL3") "," CARD("VL4")));
	assert(ytm_user_playlists(0, p, 4) == 4);
	assert(!strcmp(p[0].id, "VLLM") && !strcmp(p[1].id, "VL2") && !strcmp(p[2].id, "VL3") && !strcmp(p[3].id, "VL4"));
	expect(TV, "VLLM", 200, LIKED);
	assert(ytm_favorite_tracks(0, t, 2) == 1 && t->duration == 3723 && !strcmp(t->title, "Liked"));
	char key[YTM_ID_MAX];
	assert(ytm_key_for(t->id, key, sizeof(key)) && !strcmp(key, "track01"));
	expect(TV, "FEmusic_liked_albums", 200, GRID(CARD("VLOLAK1")));
	assert(ytm_favorite_albums(0, a, 2) == 1);
	assert(!strcmp(a->id_text, "VLOLAK1") && !strcmp(a->title, "Title") && !strcmp(a->cover, "cover"));
	expect(TV, "VLOLAK1", 200, TRACKS(SONG("01") "," SONG("02") "," SONG("03") "," SONG("04") ","
		SONG("05") "," SONG("06") "," SONG("07") "," SONG("08") "," SONG("09") "," SONG("10") ","
		SONG("11") "," SONG("12") "," SONG("13")));
	assert(ytm_library_album_tracks(a->id_text, 0, t, 13) == 13);
	for (int i = 0; i < 13; i++) {
		char title[32], id[32];
		snprintf(title, sizeof(title), "Song %02d", i + 1);
		snprintf(id, sizeof(id), "track%02d", i + 1);
		assert(ytm_key_for(t[i].id, key, sizeof(key)) && !strcmp(key, id));
		assert(!strcmp(t[i].title, title) && t[i].duration == 185 && t[i].track_number == i + 1);
	}
	// A public response includes a signed-out marker by design.
	expect(WEB, "FEmusic_new_releases", 200, PUBLIC_RELEASE);
	assert(ytm_featured_albums("new", 0, a, 2) == 1 && !strcmp(a->title, "New album"));
	expect(WEB, "MPRE1", 200, CHALLENGE);
	assert(ytm_album_tracks(a->id_text, 0, t, 2) == 0 && ytm_oauth_logged_in());
	expect(WEB, "query", 200, CHALLENGE);
	assert(ytm_search_albums("test", 0, a, 2) == 0 && ytm_oauth_logged_in());
	assert(!ytm_favorite_add_track(t->id));
	assert(sent == queued);
}

static void playlist_tracks(void) {
	ytm_playlist_t p;
	ytm_track_t t;
	char key[YTM_ID_MAX];
	expect(TV, "FEmusic_liked_playlists", 200, GRID(CARD("VLPLprivate")));
	assert(ytm_user_playlists(0, &p, 1) == 1);
	expect(TV, "\"browseId\":\"VLPLprivate\"", 200, "{\"contents\":{\"playlistVideoListRenderer\":{"
		"\"contents\":[" SONG("31") "],\"continuations\":[{\"nextContinuationData\":{\"continuation\":\"more-private\"}}]}}}");
	assert(ytm_library_playlist_tracks(p.id, 0, &t, 1) == 1 && ytm_more_pages());
	assert(t.streamable && t.track_number == 1 && ytm_key_for(t.id, key, sizeof(key)) && !strcmp(key, "track31"));
	expect(TV, "\"continuation\":\"more-private\"", 200,
		"{\"continuationContents\":{\"playlistVideoListContinuation\":{\"contents\":[" SONG("32") "]}}}");
	assert(ytm_library_playlist_tracks(p.id, 1, &t, 1) == 1 && !ytm_more_pages());
	assert(t.track_number == 2 && !strcmp(t.title, "Song 32"));

	// A denied private read must not retry anonymously or look like an empty list.
	expect(TV, "\"browseId\":\"VLPLprivate\"", 403, "{}");
	assert(ytm_library_playlist_tracks("PLprivate", 0, &t, 1) < 0 && ytm_oauth_logged_in());

	// A playlist opened from search stays on the public client even with OAuth.
	expect(WEB, "\"browseId\":\"VLPLpublic\"", 200,
		"{\"musicResponsiveListItemRenderer\":{\"playlistItemData\":{\"videoId\":\"public01\"}}}");
	assert(ytm_playlist_tracks("PLpublic", 0, &t, 1) == 1 && ytm_oauth_logged_in());
	assert(ytm_key_for(t.id, key, sizeof(key)) && !strcmp(key, "public01"));
	assert(sent == queued);
}

static void pages(void) {
	ytm_album_t a;
	ytm_track_t t;
	expect(TV, "FEmusic_liked_albums", 200, GRID(CARD("VL1") ",{\"continuationItemRenderer\":{"
		"\"continuationEndpoint\":{\"continuationCommand\":{\"token\":\"next-grid\"}}}}"));
	assert(ytm_favorite_albums(0, &a, 1) == 1 && ytm_more_pages());
	expect(TV, "\"continuation\":\"next-grid\"", 200, "{\"continuationContents\":{\"gridContinuation\":{\"items\":[" CARD("VL2") "]}}}");
	assert(ytm_favorite_albums(1, &a, 1) == 1 && !ytm_more_pages() && !strcmp(a.id_text, "VL2"));
	expect(TV, "VLLM", 200, "{\"contents\":{\"playlistVideoListRenderer\":{\"contents\":[" SONG("01") "],"
		"\"continuations\":[{\"nextContinuationData\":{\"continuation\":\"next-song\"}}]}}}");
	assert(ytm_playlist_tracks("VLLM", 0, &t, 1) == 1 && ytm_more_pages());
	expect(TV, "\"continuation\":\"next-song\"", 200, "{\"continuationContents\":{\"playlistVideoListContinuation\":{\"contents\":[" SONG("02") "]}}}");
	assert(ytm_favorite_tracks(1, &t, 1) == 1 && t.track_number == 2 && !strcmp(t.title, "Song 02") && !ytm_more_pages());
	expect(TV, "FEmusic_liked_albums", 200, GRID(""));
	assert(ytm_favorite_albums(0, &a, 1) == 0);
	expect(TV, "FEmusic_liked_albums", 200, GRID("{\"unknown\":{}}"));
	assert(ytm_favorite_albums(0, &a, 1) < 0 && ytm_logged_in());
	expect(TV, "FEmusic_liked_albums", 200, "{\"contents\":{\"tabRenderer\":{\"selected\":false,\"content\":{\"gridRenderer\":{\"items\":[]}}}}}");
	assert(ytm_favorite_albums(0, &a, 1) < 0 && ytm_logged_in());
	expect(TV, "VLLM", 200, "{\"responseContext\":{\"serviceTrackingParams\":[{\"params\":[{\"key\":\"logged_in\",\"value\":\"1\"}]}]},"
		"\"messageRenderer\":{\"signInEndpoint\":{}},\"contents\":{\"verticalListRenderer\":{\"items\":[]}}}");
	assert(ytm_favorite_tracks(0, &t, 1) == 0 && ytm_logged_in());
}

static void refresh(void) {
	ytm_track_t t;
	expect(TV, "VLLM", 401, "");
	expect(REFRESH, "refresh_token=renew", 200, NEW_TOKEN);
	expect(TV, "VLLM", 200, LIKED);
	assert(ytm_favorite_tracks(0, &t, 1) == 1 && sent == queued);
	library();
	ytm_init();
	library();
	write_file(SESSION, "access_token=old\nrefresh_token=renew\nexpires_at=1\n");
	ytm_init();
	expect(REFRESH, "refresh_token=renew", 200, NEW_TOKEN);
	library();
	ytm_init();
	library();
	expect(TV, "VLLM", 200, "{\"unknown\":{}}");
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && !strcmp(ytm_last_error(), "ytm_unreadable_reply"));
	expect(TV, "VLLM", 403, "{}");
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && ytm_logged_in());
	expect(TV, "VLLM", 0, NULL);
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && ytm_logged_in());
	expect(TV, "VLLM", 200, EMPTY);
	assert(ytm_favorite_tracks(0, &t, 1) == 0 && !ytm_last_error()[0]);
	expect(TV, "VLLM", 200, CHALLENGE);
	expect(REFRESH, "refresh_token=renew", 200, NEW_TOKEN);
	expect(TV, "VLLM", 200, CHALLENGE);
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && !ytm_logged_in() && sent == queued);
	write_file(SESSION, "access_token=old\nrefresh_token=renew\nexpires_at=1\n");
	ytm_init();
	expect(REFRESH, "refresh_token=renew", 0, NULL);
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && ytm_logged_in());
	expect(REFRESH, "refresh_token=renew", 200, NEW_TOKEN);
	expect(TV, "VLLM", 401, "");
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && !ytm_logged_in() && sent == queued);
	ytm_init();
	expect(TV, "VLLM", 401, "");
	expect(REFRESH, "refresh_token=renew", 400, "{\"error\":\"invalid_grant\"}");
	assert(ytm_favorite_tracks(0, &t, 1) < 0 && !ytm_logged_in() && !access(SESSION, F_OK));
}

static void cookies(void) {
	char why[100];
	write_file("browser.json", "{\"Cookie\":\"SAPISID=fixture\"}");
	expect(COOKIE, "VLLM", 200, CHALLENGE);
	assert(!ytm_import_session(why, sizeof(why)) && !strcmp(why, "ytm_login_rejected"));
	assert(!access("browser.json", F_OK));
	expect(COOKIE, "VLLM", 200, "{\"musicPlaylistShelfRenderer\":{\"contents\":[{\"unknown\":{}}]}}");
	assert(!ytm_import_session(why, sizeof(why)) && !strcmp(why, "ytm_unreadable_reply"));
	assert(!access("browser.json", F_OK));
	expect(COOKIE, "VLLM", 200, "{\"musicPlaylistShelfRenderer\":{\"contents\":[]}}");
	assert(ytm_import_session(why, sizeof(why)) && ytm_cookie_logged_in());
	assert(!ytm_oauth_logged_in() && access("browser.json", F_OK));
	ytm_track_t track;
	expect(COOKIE, "\"browseId\":\"VLPLprivate\"", 200,
		"{\"musicResponsiveListItemRenderer\":{\"playlistItemData\":{\"videoId\":\"cookie01\"}}}");
	assert(ytm_library_playlist_tracks("VLPLprivate", 0, &track, 1) == 1);
	for (int i = 0; i < 3; i++) {
		ytm_init();
		expect(COOKIE, "browseId", 200, CHALLENGE);
		ytm_track_t t;
		ytm_album_t a;
		ytm_playlist_t p;
		int n = i == 0 ? ytm_favorite_tracks(0, &t, 1) : i == 1 ? ytm_favorite_albums(0, &a, 1) : ytm_user_playlists(0, &p, 1);
		assert(n < 0 && !ytm_logged_in() && !strcmp(ytm_last_error(), "ytm_login_rejected"));
	}
}

int main(void) {
	char folder[] = "/tmp/sonix-ytm-XXXXXX";
	assert(mkdtemp(folder) && !chdir(folder));
	ytm_init();
	assert(!ytm_can_sign_in() && !ytm_logged_in());
	ytm_track_t track;
	assert(ytm_library_playlist_tracks("VLPLprivate", 0, &track, 1) < 0 && !strcmp(ytm_last_error(), "ytm_not_signed_in"));
	cookies();
	ytm_logout();
	write_file("streaming-keys.ini", "[youtube]\nclient_id = unit+id\nclient_secret = test&only\n");
	streamkeys_init();
	assert(ytm_can_sign_in());
	login();
	library();
	playlist_tracks();
	pages();
	refresh();
	assert(sent == queued);
	assert(!unlink(SESSION) && !unlink("streaming-keys.ini") && !chdir("/") && !rmdir(folder));
	puts("ytm_library: OK");
}
