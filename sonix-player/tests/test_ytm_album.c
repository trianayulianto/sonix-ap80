// Exercise the provider against scripted HTTP responses, never a real account.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/core/json.h"
#include "src/system/net/http.h"
#include "src/system/streaming/ytm_album.h"

const char *tr(const char *key) { return key; }
const char *lang_current(void) { return "English"; }
const char *storage_sd_root(void) { return NULL; }
const char *http_last_error(void) { return "offline"; }
char *http_url_encode(const char *in, char *out, size_t size) {
	snprintf(out, size, "%s", in);
	return out;
}

static const char *browse_reply;
static const char *action_reply = "{}";
static int browses, writes;
static char target[YTM_ID_MAX], last_browse[YTM_ID_MAX];
static bool liked;

bool http_request(const char *url, const http_req_t *req, char **out, size_t *len, size_t limit, int timeout, int *status) {
	(void)limit;
	(void)timeout;
	assert(!strcmp(req->method, "POST"));
	assert(strstr(req->extra_headers, "Authorization: SAPISIDHASH "));
	const char *reply;
	json_doc_t body;
	assert(json_parse(req->body, &body));
	if (strstr(url, "/browse?") || strstr(url, "/search?")) {
		json_obj_str(&body, json_root(&body), "browseId", last_browse, sizeof(last_browse));
		browses++;
		reply = browse_reply;
	} else {
		liked = strstr(url, "/like/like?") != NULL;
		assert(liked || strstr(url, "/like/removelike?"));
		assert(!strstr(req->body, "MPRE") && !strstr(req->body, "videoId"));
		assert(json_str(&body, json_path(&body, json_root(&body), "target.playlistId"), target, sizeof(target)));
		writes++;
		reply = action_reply;
	}
	json_free(&body);
	if (!reply) {
		return false;
	}
	*out = strdup(reply);
	*len = strlen(reply);
	*status = 200;
	return true;
}

static void test_playlist_search(void) {
	ytm_playlist_t row;
	browse_reply = "{\"musicResponsiveListItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"VLRDCLAKexample\",\"pageType\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}}}}";
	assert(ytm_search_playlists("query", 0, &row, 1) == 1);
	assert(!strcmp(row.id, "VLRDCLAKexample") && !ytm_album_state(row.id).favorite);
	int reads = browses;
	action_reply = NULL;
	assert(!ytm_favorite_add_album(row.id) && !ytm_album_state(row.id).favorite);
	action_reply = "{}";
	assert(ytm_favorite_add_album(row.id));
	assert(browses == reads && liked && !strcmp(target, "RDCLAKexample"));
	assert(ytm_album_state(row.id).favorite);

	// A row without a Library toggle doesn't undo a successful write.
	assert(ytm_search_playlists("query", 0, &row, 1) == 1);
	assert(ytm_album_state(row.id).favorite);
	action_reply = NULL;
	assert(!ytm_favorite_remove_album(row.id));
	assert(ytm_album_state(row.id).favorite);
	action_reply = "{}";
	assert(ytm_favorite_remove_album(row.id));
	assert(!liked && !strcmp(target, "RDCLAKexample") && !ytm_album_state(row.id).favorite);

	// Search can also return an already saved playlist.
	browse_reply = "{\"musicResponsiveListItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"VLPLsaved\",\"pageType\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}},"
				   "\"menu\":{\"menuRenderer\":{\"items\":[{\"toggleMenuServiceItemRenderer\":{"
				   "\"isToggled\":true,\"toggledServiceEndpoint\":{\"likeEndpoint\":{"
				   "\"status\":\"INDIFFERENT\",\"target\":{\"playlistId\":\"PLsaved\"}}}}}]}}}}";
	assert(ytm_search_playlists("query", 0, &row, 1) == 1);
	assert(row.can_remove && ytm_album_state(row.id).favorite);

	// Only a matching toggle can override the cached state.
	browse_reply = "{\"musicResponsiveListItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"VLPLsaved\",\"pageType\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}},"
				   "\"menu\":{\"menuRenderer\":{\"items\":[{\"toggleMenuServiceItemRenderer\":{"
				   "\"isToggled\":true,\"toggledServiceEndpoint\":{\"likeEndpoint\":{"
				   "\"status\":\"INDIFFERENT\",\"target\":{\"playlistId\":\"PLother\"}}}}},"
				   "{\"toggleMenuServiceItemRenderer\":{\"isToggled\":false,\"defaultServiceEndpoint\":{"
				   "\"likeEndpoint\":{\"status\":\"LIKE\",\"target\":{\"playlistId\":\"PLsaved\"}}}}}]}}}}";
	assert(ytm_search_playlists("query", 0, &row, 1) == 1);
	assert(!row.can_remove && !ytm_album_state(row.id).favorite);

	browse_reply = "{\"musicResponsiveListItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"VLPL012345678901234567890123456789012345678901234567890123456789\","
				   "\"pageType\":\"MUSIC_PAGE_TYPE_PLAYLIST\"}}}}";
	assert(ytm_search_playlists("query", 0, &row, 1) == 0);

	int before = writes;
	assert(!ytm_favorite_add_album("VL"));
	assert(!ytm_favorite_add_album("VLMPREb_wrong"));
	assert(!ytm_favorite_add_album("VLPL/bad"));
	assert(!ytm_favorite_add_album("RDAMradio"));
	assert(writes == before);
}

int main(void) {
	char dir[] = "build_tests/ytm-album-XXXXXX", path[128];
	assert(mkdtemp(dir));
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	snprintf(path, sizeof(path), "%s/ytmusic_session.ini", dir);
	FILE *file = fopen(path, "w");
	assert(file);
	fputs("cookie=SAPISID=TEST\n", file);
	fclose(file);
	ytm_init();
	assert(ytm_logged_in());

	// Browsing the album already gave us the target. No second browse on tap.
	ytm_track_t track;
	browse_reply = "{\"musicResponsiveHeaderRenderer\":{\"audioPlaylistId\":\"OLAK5uy_first\"}}";
	assert(ytm_album_tracks("MPREb_first", 0, &track, 1) == 0);
	assert(ytm_favorite_add_album("MPREb_first"));
	assert(browses == 1 && writes == 1 && liked && !strcmp(target, "OLAK5uy_first"));
	assert(ytm_album_state("MPREb_first").favorite);

	// Only successful writes change the next menu action.
	action_reply = NULL;
	assert(!ytm_favorite_remove_album("MPREb_first"));
	assert(ytm_album_state("MPREb_first").favorite);
	action_reply = "{}";
	assert(ytm_favorite_remove_album("MPREb_first"));
	assert(browses == 1 && !liked && !strcmp(target, "OLAK5uy_first"));
	assert(!ytm_album_state("MPREb_first").favorite);

	// A bare search row needs one browse, not one per item in the list.
	ytm_album_t row;
	browse_reply = "{\"musicResponsiveListItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"MPREb_second\",\"pageType\":\"MUSIC_PAGE_TYPE_ALBUM\"}}}}";
	assert(ytm_search_albums("query", 0, &row, 1) == 1);
	assert(browses == 2);
	browse_reply = "{\"musicResponsiveHeaderRenderer\":{\"buttons\":["
				   "{\"watchEndpoint\":{\"playlistId\":\"RDAMradio\"}},"
				   "{\"musicPlayButtonRenderer\":{\"playNavigationEndpoint\":{"
				   "\"watchPlaylistEndpoint\":{\"playlistId\":\"OLAK5uy_second\"}}}}]},"
				   "\"related\":{\"audioPlaylistId\":\"OLAK5uy_unrelated\"}}";
	assert(ytm_favorite_add_album(row.id_text));
	assert(browses == 3 && !strcmp(last_browse, "MPREb_second"));
	assert(liked && !strcmp(target, "OLAK5uy_second"));
	assert(ytm_album_state(row.id_text).favorite && !ytm_album_state("MPREb_first").favorite);

	// An active Library toggle is removable straight from a card, too.
	browse_reply = "{\"musicTwoRowItemRenderer\":{\"navigationEndpoint\":{\"browseEndpoint\":{"
				   "\"browseId\":\"MPREb_third\",\"pageType\":\"MUSIC_PAGE_TYPE_ALBUM\"}},"
				   "\"menu\":{\"menuRenderer\":{\"items\":[{\"toggleMenuServiceItemRenderer\":{"
				   "\"isToggled\":true,\"toggledServiceEndpoint\":{\"likeEndpoint\":{"
				   "\"status\":\"INDIFFERENT\",\"target\":{\"playlistId\":\"OLAK5uy_third\"}}}}}]}}}}";
	assert(ytm_featured_albums("new", 0, &row, 1) == 1);
	assert(ytm_album_state(row.id_text).favorite);
	assert(ytm_favorite_remove_album(row.remove_id));
	assert(!liked && !strcmp(target, "OLAK5uy_third") && !ytm_album_state(row.id_text).favorite);
	assert(ytm_favorite_add_album(row.id_text));
	assert(browses == 4 && liked && !strcmp(target, "OLAK5uy_third"));

	// Removing a saved mix uses the same worker, but no album lookup.
	assert(ytm_favorite_remove_album("VLRDmix"));
	assert(browses == 4 && !liked && !strcmp(target, "RDmix"));

	// An inactive toggle supplies the LIKE target. A failed add must leave it off.
	browse_reply = "{\"musicDetailHeaderRenderer\":{\"buttons\":[{\"toggleButtonRenderer\":{"
				   "\"isToggled\":false,\"defaultServiceEndpoint\":{\"likeEndpoint\":{"
				   "\"status\":\"LIKE\",\"target\":{\"playlistId\":\"OLAK5uy_fourth\"}}}}}]}}";
	action_reply = NULL;
	assert(!ytm_favorite_add_album("MPREb_fourth"));
	assert(!strcmp(ytm_last_error(), "offline") && !ytm_album_state("MPREb_fourth").favorite);
	action_reply = "{}";
	assert(ytm_favorite_add_album("MPREb_fourth"));
	assert(browses == 5 && liked && !strcmp(target, "OLAK5uy_fourth"));

	int before = writes;
	browse_reply = "{\"musicDetailHeaderRenderer\":{\"audioPlaylistId\":\"MPREb_wrong\"},"
				   "\"related\":{\"watchEndpoint\":{\"playlistId\":\"OLAK5uy_unrelated\"}}}";
	assert(!ytm_favorite_add_album("MPREb_missing"));
	assert(!strcmp(ytm_last_error(), "ytm_playlist_without_id"));
	assert(writes == before && !ytm_album_state("MPREb_missing").favorite);

	test_playlist_search();
	before = writes;
	int reads = browses;
	ytm_logout();
	assert(!ytm_album_state("VLPLsaved").playlist_id[0]);
	assert(!ytm_album_state("MPREb_second").favorite);
	assert(!ytm_album_state("MPREb_second").playlist_id[0]);
	assert(!ytm_favorite_add_album("MPREb_first"));
	assert(!strcmp(ytm_last_error(), "ytm_not_signed_in"));
	assert(browses == reads && writes == before);
	assert(!unlink(path));
	assert(!rmdir(dir));
	puts("test_ytm_album: ok");
	return 0;
}
