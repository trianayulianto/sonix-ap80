// Exercise the account worker and production YTM parser with signed, local fixtures only.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/core/json.h"
#include "src/system/net/http.h"
#include "src/system/streaming/ytmsync.h"

void thread_be_background(const char *name) { (void)name; }
const char *tr(const char *key) { return key; }
const char *lang_current(void) { return "English"; }
const char *storage_sd_root(void) { return NULL; }
const char *http_last_error(void) { return "offline"; }
char *http_url_encode(const char *in, char *out, size_t size) {
	snprintf(out, size, "%s", in);
	return out;
}

static struct {
	const char *endpoint, *fields, *reply;
	int status;
} script[32];
static int sent, expected;

static void expect(const char *endpoint, const char *fields, const char *reply) {
	assert(expected < 32);
	script[expected].endpoint = endpoint;
	script[expected].fields = fields;
	script[expected].reply = reply;
	script[expected++].status = 200;
}

bool http_request(const char *url, const http_req_t *req, char **out, size_t *len, size_t limit, int timeout, int *status) {
	(void)limit;
	(void)timeout;
	assert(sent < expected);
	assert(strstr(url, script[sent].endpoint));
	assert(!strcmp(req->method, "POST") && strstr(req->extra_headers, "Authorization: SAPISIDHASH "));
	assert(strstr(req->body, script[sent].fields));
	json_doc_t body;
	assert(json_parse(req->body, &body));
	if (strstr(url, "/browse/edit_playlist?")) {
		assert(json_len(&body, json_get(&body, json_root(&body), "actions")) == 1);
	}
	json_free(&body);
	const char *reply = script[sent].reply;
	*status = script[sent++].status;
	if (!reply) {
		return false;
	}
	*out = strdup(reply);
	*len = strlen(reply);
	return true;
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static bool complete, success;

static void done(bool ok, const char *error, void *user) {
	(void)user;
	assert(ok || (error && *error));
	pthread_mutex_lock(&lock);
	success = ok;
	complete = true;
	pthread_cond_signal(&ready);
	pthread_mutex_unlock(&lock);
}

static void changed(void) { done(true, NULL, NULL); }

static void wait_result(bool want) {
	pthread_mutex_lock(&lock);
	while (!complete) {
		pthread_cond_wait(&ready, &lock);
	}
	assert(success == want && sent == expected);
	complete = false;
	pthread_mutex_unlock(&lock);
}

#define SONG(id) "{\"musicResponsiveListItemRenderer\":{\"playlistItemData\":{\"videoId\":\"" id "\"}}}"
#define LIKES_PAGE "{\"rows\":[" SONG("abcdefghijk") "],\"continuationCommand\":{\"token\":\"likes2\"}}"
#define OK "{\"status\":\"STATUS_SUCCEEDED\"}"
#define REFUSED "{\"status\":\"STATUS_FAILED\"}"

static void favorites(void) {
	long ids[10];
	expect("/browse?", "VLLM", LIKES_PAGE);
	expect("/browse?", "likes2", NULL);
	assert(ytm_favorite_track_ids(ids, 10) == -1);
	expect("/browse?", "VLLM", LIKES_PAGE);
	expect("/browse?", "likes2", LIKES_PAGE);
	assert(ytm_favorite_track_ids(ids, 10) == -1);

	expect("/browse?", "VLLM", LIKES_PAGE);
	expect("/browse?", "\"continuation\":\"likes2\"", SONG("12345678901"));
	ytmsync_favorites_refresh(changed);
	wait_result(true);
	long id = ytm_id_for("12345678901");
	assert(ytmsync_favorites_known() && ytmsync_is_favorite(id));
	assert(ytmsync_is_favorite(ytm_id_for("abcdefghijk")));
	expect("/like/removelike?", "\"videoId\":\"12345678901\"", REFUSED);
	ytmsync_favorite_toggle(id, false, done, NULL);
	wait_result(false);
	assert(ytmsync_is_favorite(id));
	expect("/like/removelike?", "12345678901", "{}");
	ytmsync_favorite_toggle(id, false, done, NULL);
	wait_result(true);
	assert(!ytmsync_is_favorite(id));
	expect("/like/like?", "12345678901", "{\"error\":{}}");
	ytmsync_favorite_toggle(id, true, done, NULL);
	wait_result(false);
	assert(!ytmsync_is_favorite(id));
}

#define CARD(id, menu) "{\"musicTwoRowItemRenderer\":{\"title\":{\"runs\":[{\"text\":\"" id "\"}]}," \
	"\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"VL" id "\",\"pageType\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}}," \
	"\"menu\":{\"menuRenderer\":{\"items\":[" menu "]}}}}"
#define DELETE(id) "{\"deletePlaylistEndpoint\":{\"playlistId\":\"" id "\"}}"
#define EDIT(id) "{\"menuNavigationItemRenderer\":{\"navigationEndpoint\":{\"playlistEditorEndpoint\":{\"playlistId\":\"" id "\"}}}}"
#define ADD(id) "\"playlistId\":\"" id "\",\"actions\":[{\"action\":\"ACTION_ADD_VIDEO\",\"addedVideoId\":\"abcdefghijk\"}]"

static void picker(long id) {
	ytmsync_playlist_create_with("Missing ID", 0, done, NULL);
	wait_result(false);
	// An entire page of non-editable cards, including a misleading menu.
	expect("/browse?", "FEmusic_liked_playlists", "{\"rows\":[" CARD("PLsaved", "") "," CARD("LM", DELETE("LM")) ","
		   CARD("PLother", EDIT("PLmine")) "],\"nextContinuationData\":{\"continuation\":\"cards2\"}}");
	expect("continuation=cards2", "context", "{\"rows\":[" CARD("PLmine", DELETE("PLmine")) "," CARD("PLedit", EDIT("PLedit")) "]}");
	ytmsync_playlists_refresh(changed);
	wait_result(true);
	ytm_playlist_t rows[4];
	assert(ytmsync_playlists_known() && ytmsync_playlists(rows, 4) == 2);
	assert(!strcmp(rows[0].id, "VLPLmine") && rows[0].can_edit && rows[0].can_delete);
	assert(!strcmp(rows[1].id, "VLPLedit") && rows[1].can_edit && !rows[1].can_delete);
	expect("/browse/edit_playlist?", ADD("PLedit"), OK);
	ytmsync_playlist_add(rows[1].id, id, done, NULL);
	wait_result(true);
	expect("/playlist/create?", "\"title\":\"My \\\"Mix\\\"\",\"description\":\"\",\"privacyStatus\":\"PRIVATE\"", "{\"playlistId\":\"PLnew\"}");
	expect("/browse/edit_playlist?", ADD("PLnew"), OK);
	ytmsync_playlist_create_with("My \"Mix\"", id, done, NULL);
	wait_result(true);
	assert(!ytmsync_playlists_known());
	expect("/browse?", "FEmusic_liked_playlists", CARD("PLmine", DELETE("PLmine")));
	ytmsync_playlists_refresh(changed);
	wait_result(true);
	assert(ytmsync_playlists_known());
	expect("/playlist/create?", "PRIVATE", "{\"playlistId\":\"PLnew\"}");
	expect("/browse/edit_playlist?", ADD("PLnew"), REFUSED);
	ytmsync_playlist_create_with("Mix", id, done, NULL);
	wait_result(false);
	assert(!ytmsync_playlists_known());
}

#define ENTRY(pl, vid, set, row) "{\"musicResponsiveListItemRenderer\":{\"playlistItemData\":{\"videoId\":\"abcdefghijk\"," \
	"\"playlistSetVideoId\":\"" row "\"},\"menu\":{\"menuRenderer\":{\"items\":[{\"menuServiceItemRenderer\":{\"serviceEndpoint\":" \
	"{\"playlistEditEndpoint\":{\"playlistId\":\"" pl "\",\"actions\":[{\"action\":\"ACTION_REMOVE_VIDEO\",\"removedVideoId\":\"" \
	vid "\",\"setVideoId\":\"" set "\"}]}}}}]}}}}"

static void remove_occurrence(long id) {
	ytm_track_t rows[6];
	expect("/browse?", "VLPLmine", "{\"rows\":[" ENTRY("PLmine", "abcdefghijk", "first", "first") ","
		   ENTRY("PLmine", "abcdefghijk", "second", "second") "," ENTRY("PLother", "abcdefghijk", "x", "x") ","
		   ENTRY("PLmine", "other", "x", "x") "," ENTRY("PLmine", "abcdefghijk", "x", "y") "," SONG("abcdefghijk") "]}");
	assert(ytm_playlist_tracks("VLPLmine", 0, rows, 6) == 6);
	assert(rows[0].id == rows[1].id && rows[1].id == id);
	assert(!strcmp(rows[0].set_video_id, "first") && !strcmp(rows[1].set_video_id, "second"));
	for (int i = 2; i < 6; i++) {
		assert(!rows[i].set_video_id[0]);
	}
	assert(!ytm_playlist_remove_track("VLLM", id, "first"));
	assert(!ytm_playlist_remove_track("VLPLmine", id, ""));
	assert(!ytm_playlist_remove_track("VLPLmine", id, "bad\""));
	assert(!ytm_playlist_add_track("VLRDmix", id));
	expect("/browse/edit_playlist?", "\"playlistId\":\"PLmine\",\"actions\":[{\"action\":\"ACTION_REMOVE_VIDEO\","
		   "\"removedVideoId\":\"abcdefghijk\",\"setVideoId\":\"second\"}]", OK);
	ytmsync_playlist_remove_track("VLPLmine", id, rows[1].set_video_id, done, NULL);
	memset(rows, 0, sizeof(rows)); // job owns its copy
	wait_result(true);
	assert(ytmsync_is_favorite(id));
	expect("/browse/edit_playlist?", "first", "{}");
	assert(!ytm_playlist_remove_track("VLPLmine", id, "first"));
	expect("/browse/edit_playlist?", "first", REFUSED);
	script[expected - 1].status = 403;
	assert(!ytm_playlist_remove_track("VLPLmine", id, "first")); // no anonymous retry
}

int main(void) {
	alarm(15);
	char dir[] = "build_tests/ytm-playlist-XXXXXX", path[128];
	assert(mkdtemp(dir));
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	snprintf(path, sizeof(path), "%s/ytmusic_session.ini", dir);
	FILE *file = fopen(path, "w");
	assert(file);
	fputs("cookie=SAPISID=TEST\n", file);
	fclose(file);
	ytm_init();
	long id = ytm_id_for("abcdefghijk");
	favorites();
	picker(id);
	remove_occurrence(id);
	ytm_logout();
	ytmsync_forget();
	assert(!ytmsync_is_favorite(id) && !ytmsync_playlists_known());
	assert(!ytm_playlist_add_track("VLPLmine", id) && !ytm_favorite_add_track(id));
	assert(sent == expected);
	assert(!unlink(path) && !rmdir(dir));
	puts("test_ytm_playlist: ok");
	return 0;
}
