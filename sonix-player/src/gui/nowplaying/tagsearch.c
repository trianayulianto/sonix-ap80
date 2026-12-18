#include "tagsearch.h"
#include "src/gui/shell/scrolltext.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/library/metadata.h"
#include "src/system/library/coverchoice.h"
#include "src/system/library/musicbrainz.h"
#include "src/system/library/tagfix.h"
#include "src/system/net/wifi.h"
#include "src/system/playback/device_state.h"

lv_obj_t *tagsearch_screen;

#define ROW_HEIGHT 92
#define ROW_RADIUS 12
#define APPLY_W 230
#define COVER_ONLY_W 150
#define COVER_PREVIEW 220 // the picture of the release on its preview
#define COVER_FETCH 1200  // the size saved to the card
#define APPLY_H 64
// An album bigger than this is a folder of everything, not a record.
#define MAX_LOCAL 300
#define RETAG_POLL_MS 400

// One file of the album, as its tags read now.
typedef struct {
	char path[1024];
	char name[256]; // the file's own name, for a track nothing matched
	char title[256];
	int track;
	int disc;
} local_t;

static lv_obj_t *title_label;
static lv_obj_t *list;		   // the releases
static lv_obj_t *preview;	   // what one of them would make of the tracks
static lv_obj_t *preview_text; // inside `preview`
static lv_obj_t *apply_bar;	   // Apply, under the preview
static lv_obj_t *apply_btn;
static lv_obj_t *cover_only_btn; // saves the cover alone, beside Apply
static lv_obj_t *preview_cover;		 // the release's front cover, on top of the preview
static lv_obj_t *preview_cover_note; // or why there is none
// The front cover of the release on the preview, from the Cover Art Archive:
// the file as it came (what is saved) and the picture shown.
static char *cover_jpeg;
static size_t cover_len;
static cover_image_t cover_pic;

static local_t *locals;
static int local_count;
static bool has_fixes; // some file of the album already has corrections
static mb_release_t *releases;
static int release_count;

// The release on the preview, and what each local file would take from it.
static mb_release_full_t picked;
static bool previewing;
static int *match; // per local file: an index into picked.tracks, or -1

static bool busy; // a search or a lookup is out
// What was searched for last; the query layer starts from it.
static char query_album[256];
static char query_artist[256];
static bool opened_from_player;
// The album's value in the library before Apply, and a file of it: once the
// files are read again the list showing that album follows it to its new name.
static char album_before[256];
static char album_file[1024];
static lv_timer_t *retag_timer;
static gui_config_t *page_cfg;
static int page_pad(void) { return page_cfg ? page_cfg->padding : 16; }

// ---------------------------------------------------------------------------
// matching the files to the release's tracks
// ---------------------------------------------------------------------------

// Letters and digits only, lower case: "Don't Stop (Remastered)" and
// "dont stop remastered" are the same title.
static void fold(const char *in, char *out, size_t size) {
	size_t w = 0;
	for (const unsigned char *p = (const unsigned char *)in; *p && w + 1 < size; p++) {
		if (*p >= 0x80 || isalnum(*p)) {
			out[w++] = (char)tolower(*p);
		}
	}
	out[w] = '\0';
}

static int path_cmp(const void *a, const void *b) {
	return strcmp(((const local_t *)a)->path, ((const local_t *)b)->path);
}

// Title first, since a wrong number is often what is being fixed; then disc
// and track number; then, when the counts agree, file order for the rest.
static void match_tracks(void) {
	free(match);
	match = calloc((size_t)(local_count > 0 ? local_count : 1), sizeof(*match));
	bool *used = calloc((size_t)(picked.track_count > 0 ? picked.track_count : 1), sizeof(*used));
	if (!match || !used) {
		free(used);
		return;
	}
	for (int i = 0; i < local_count; i++) {
		match[i] = -1;
	}

	char a[256], b[256];
	for (int i = 0; i < local_count; i++) {
		fold(locals[i].title, a, sizeof(a));
		if (!a[0]) {
			continue;
		}
		for (int t = 0; t < picked.track_count; t++) {
			fold(picked.tracks[t].title, b, sizeof(b));
			if (!used[t] && strcmp(a, b) == 0) {
				match[i] = t;
				used[t] = true;
				break;
			}
		}
	}

	bool one_disc = picked.release.discs <= 1;
	for (int i = 0; i < local_count; i++) {
		if (match[i] >= 0 || locals[i].track <= 0) {
			continue;
		}
		int disc = locals[i].disc > 0 ? locals[i].disc : 1;
		for (int t = 0; t < picked.track_count; t++) {
			const mb_track_t *m = &picked.tracks[t];
			if (!used[t] && m->position == locals[i].track && (one_disc || m->disc == disc)) {
				match[i] = t;
				used[t] = true;
				break;
			}
		}
	}

	if (local_count == picked.track_count) {
		int t = 0;
		for (int i = 0; i < local_count; i++) {
			if (match[i] >= 0) {
				continue;
			}
			while (t < picked.track_count && used[t]) {
				t++;
			}
			if (t < picked.track_count) {
				match[i] = t;
				used[t] = true;
			}
		}
	}
	free(used);
}

// ---------------------------------------------------------------------------
// the page
// ---------------------------------------------------------------------------

static void show_list(void) {
	previewing = false;
	lv_label_set_text(title_label, tr("tags_results"));
	lv_obj_set_hidden(preview, true);
	lv_obj_set_hidden(apply_bar, true);
	lv_obj_set_hidden(list, false);
}

static int order_cmp(const void *a, const void *b) {
	int x = *(const int *)a, y = *(const int *)b;
	int tx = match[x], ty = match[y];
	if ((tx < 0) != (ty < 0)) {
		return tx < 0 ? 1 : -1;
	}
	if (tx >= 0 && tx != ty) {
		return tx - ty;
	}
	return strcmp(locals[x].path, locals[y].path);
}

static void show_preview(void) {
	match_tracks();
	if (!match) {
		return;
	}
	int matched = 0;
	for (int i = 0; i < local_count; i++) {
		matched += match[i] >= 0;
	}

	size_t size = 512 + (size_t)local_count * 300;
	char *text = malloc(size);
	int *order = malloc(sizeof(int) * (size_t)local_count);
	if (!text || !order) {
		free(text);
		free(order);
		return;
	}
	for (int i = 0; i < local_count; i++) {
		order[i] = i;
	}
	qsort(order, (size_t)local_count, sizeof(int), order_cmp);

	const mb_release_t *r = &picked.release;
	size_t used = 0;
	used += (size_t)snprintf(text + used, size - used, "%s\n%s", r->title, r->artist);
	if (r->year > 0) {
		used += (size_t)snprintf(text + used, size - used, " (%d)", r->year);
	}
	char counted[96];
	snprintf(counted, sizeof(counted), tr("tags_matched"), matched, local_count);
	used += (size_t)snprintf(text + used, size - used, "\n%s\n", counted);
	bool discs = r->discs > 1;
	for (int k = 0; k < local_count && used + 1 < size; k++) {
		int i = order[k];
		if (match[i] >= 0) {
			const mb_track_t *m = &picked.tracks[match[i]];
			if (discs) {
				used += (size_t)snprintf(text + used, size - used, "\n%d-%02d  %s", m->disc, m->position, m->title);
			} else {
				used += (size_t)snprintf(text + used, size - used, "\n%02d  %s", m->position, m->title);
			}
		} else {
			used += (size_t)snprintf(text + used, size - used, "\n?  %s", locals[i].name);
		}
		if (used >= size) {
			used = size - 1;
		}
	}
	free(order);

	previewing = true;
	lv_label_set_text(title_label, r->title[0] ? r->title : tr("tags_results"));
	lv_image_set_src(preview_cover, NULL);
	if (cover_pic.pixels) {
		lv_image_set_src(preview_cover, &cover_pic.dsc);
	}
	lv_obj_set_hidden(preview_cover, !cover_pic.pixels);
	lv_label_set_text(preview_cover_note, tr("tags_cover_none"));
	lv_obj_set_hidden(preview_cover_note, cover_pic.pixels != NULL);
	lv_obj_set_hidden(cover_only_btn, !cover_jpeg);
	lv_obj_align(apply_btn, cover_jpeg ? LV_ALIGN_RIGHT_MID : LV_ALIGN_CENTER, cover_jpeg ? -page_pad() : 0, 0);
	lv_label_set_text(preview_text, text);
	free(text);
	lv_obj_scroll_to_y(preview, 0, LV_ANIM_OFF);
	lv_obj_set_hidden(list, true);
	lv_obj_set_hidden(preview, false);
	lv_obj_set_hidden(apply_bar, false);
}

static bool query_open(void);
static void query_hide(void);

static void cover_forget(void) {
	if (preview_cover) {
		lv_image_set_src(preview_cover, NULL);
	}
	cover_free(&cover_pic);
	free(cover_jpeg);
	cover_jpeg = NULL;
	cover_len = 0;
}

static bool back_guard(void) {
	if (query_open()) {
		query_hide();
		return true;
	}
	if (!previewing) {
		return false;
	}
	show_list();
	return true;
}

static bool back_peek(void) { return previewing || query_open(); }

// The library reads the files again on its own thread; once it is done the
// player shows the new tags too.
static void retag_tick_cb(lv_timer_t *t) {
	(void)t;
	if (library_scan_running()) {
		return;
	}
	lv_timer_delete(retag_timer);
	retag_timer = NULL;
	device_state_reread_tags();
	player_refresh_now_playing();
	// The album page showing the album follows it: under its new name, or
	// read again under the same one for the new titles and numbers.
	char album_after[256] = "";
	if (album_before[0] && album_file[0] && library_track_album_value(album_file, album_after, sizeof(album_after)) &&
		album_after[0]) {
		medialist_album_renamed(album_before, album_after);
	}
}

static void retag_watch(void) {
	snprintf(album_file, sizeof(album_file), "%s", local_count > 0 ? locals[0].path : "");
	if (!retag_timer) {
		retag_timer = lv_timer_create(retag_tick_cb, RETAG_POLL_MS, NULL);
	}
}

static const char **local_paths(void) {
	const char **paths = malloc(sizeof(char *) * (size_t)(local_count > 0 ? local_count : 1));
	for (int i = 0; paths && i < local_count; i++) {
		paths[i] = locals[i].path;
	}
	return paths;
}

static void apply_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active() || !previewing || !match) {
		return;
	}
	if (library_scan_running()) {
		toast_error("tags_library_busy");
		return;
	}
	tagfix_t *fixes = calloc((size_t)local_count, sizeof(*fixes));
	const char **paths = local_paths();
	if (!fixes || !paths) {
		free(fixes);
		free(paths);
		return;
	}
	const mb_release_t *r = &picked.release;
	for (int i = 0; i < local_count; i++) {
		tagfix_t *f = &fixes[i];
		snprintf(f->album, sizeof(f->album), "%s", r->title);
		snprintf(f->album_artist, sizeof(f->album_artist), "%s", r->artist);
		snprintf(f->release_id, sizeof(f->release_id), "%s", r->id);
		f->year = r->year;
		if (match[i] >= 0) {
			const mb_track_t *m = &picked.tracks[match[i]];
			snprintf(f->title, sizeof(f->title), "%s", m->title);
			snprintf(f->artist, sizeof(f->artist), "%s", m->artist);
			f->track_number = m->position;
			f->disc_number = m->disc;
		}
	}
	bool saved = tagfix_set_many(paths, fixes, local_count);
	free(fixes);
	if (!saved) {
		free(paths);
		toast_error("tags_not_saved");
		return;
	}
	library_retag_files(paths, local_count);
	// The release's cover with its tags, when it has one.
	bool cover_saved = cover_jpeg && coverchoice_save(paths, local_count, cover_jpeg, cover_len);
	free(paths);
	retag_watch();
	show_list();
	back_btn_cb(NULL); // back into the player
	if (cover_saved) {
		player_refresh_now_playing();
	}
	toast_success(cover_saved ? "tags_saved_with_cover" : "tags_saved");
}

static void cover_only_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active() || !previewing || !cover_jpeg) {
		return;
	}
	const char **paths = local_paths();
	if (!paths) {
		return;
	}
	bool saved = coverchoice_save(paths, local_count, cover_jpeg, cover_len);
	free(paths);
	if (!saved) {
		toast_error("tags_cover_not_saved");
		return;
	}
	show_list();
	back_btn_cb(NULL);
	player_refresh_now_playing();
	toast_success("tags_cover_saved");
}

static void restore_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	if (library_scan_running()) {
		toast_error("tags_library_busy");
		return;
	}
	const char **paths = local_paths();
	if (!paths) {
		return;
	}
	bool removed = tagfix_remove_many(paths, local_count);
	if (removed) {
		library_retag_files(paths, local_count);
	}
	if (coverchoice_remove(paths, local_count)) {
		removed = true;
		player_refresh_now_playing();
	}
	free(paths);
	if (!removed) {
		toast_error("tags_not_saved");
		return;
	}
	retag_watch();
	back_btn_cb(NULL);
	toast_success("tags_restored");
}

// ---------------------------------------------------------------------------
// asking MusicBrainz, off the interface thread
// ---------------------------------------------------------------------------

typedef struct {
	local_t *locals;
	int local_count;
	char album[256];
	char artist[256];
	mb_result_t result;
	mb_release_t *releases;
	int count;
	bool has_fixes;
	bool from_player;
	char album_value[256]; // the album's value in the library, see library_track_album_value()
	bool manual;		   // typed on the page: the files are the ones already listed
	bool ask;			   // nothing to search with: the page opens on the query layer
} search_job_t;

typedef struct {
	char id[40];
	mb_result_t result;
	mb_release_full_t release;
	char *jpeg; // the release's front cover, or NULL
	size_t jpeg_len;
	cover_image_t pic; // it, made small for the preview
} lookup_job_t;

static void lookup_job_free(lookup_job_t *job) {
	musicbrainz_release_free(&job->release);
	free(job->jpeg);
	cover_free(&job->pic);
	free(job);
}

static void search_error(mb_result_t result) {
	toast_error(result == MB_NETWORK ? "tags_network" : result == MB_NO_TAGS ? "tags_no_album" : "tags_not_found");
}

static void add_row(int index);
static void add_restore_row(void);

static void query_show(void);
static void add_query_row(void);

static void search_done(void *arg) {
	search_job_t *job = arg;
	busy = false;
	toast_busy_end();
	// MusicBrainz out of reach before the page is up: nothing to show yet.
	if (!job->manual && !job->ask && job->count == 0 && job->result == MB_NETWORK && !job->has_fixes) {
		search_error(job->result);
		free(job->locals);
		free(job);
		return;
	}
	if (!job->manual) {
		free(locals);
		locals = job->locals;
		local_count = job->local_count;
		has_fixes = job->has_fixes;
		opened_from_player = job->from_player;
		snprintf(album_before, sizeof(album_before), "%s", job->album_value);
	}
	snprintf(query_album, sizeof(query_album), "%s", job->album);
	snprintf(query_artist, sizeof(query_artist), "%s", job->artist);
	free(releases);
	releases = job->releases;
	release_count = job->count;
	bool manual = job->manual, ask = job->ask;
	mb_result_t result = job->result;
	free(job);

	lv_obj_clean(list);
	add_query_row();
	if (has_fixes) {
		add_restore_row();
	}
	for (int i = 0; i < release_count; i++) {
		add_row(i);
	}
	lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
	show_list();

	if (!manual) {
		if (opened_from_player) {
			player_sheet_close(false);
			switch_screen(tagsearch_screen);
			switcher_set_player_return(tagsearch_screen);
		} else {
			switch_screen(tagsearch_screen);
			switcher_set_player_return(NULL);
		}
	}
	if (ask) {
		query_show();
	} else if (release_count == 0) {
		search_error(result);
		if (result != MB_NETWORK) {
			query_show();
		}
	}
}

static void *search_worker(void *arg) {
	search_job_t *job = arg;
	for (int i = 0; !job->manual && i < job->local_count; i++) {
		song_metadata_t *tags = malloc(sizeof(*tags));
		if (!tags) {
			break;
		}
		local_t *l = &job->locals[i];
		metadata_read(l->path, tags);
		snprintf(l->title, sizeof(l->title), "%s", tags->title);
		l->track = tags->track_number;
		l->disc = tags->disc_number;
		job->has_fixes |= tagfix_has(l->path) || coverchoice_epoch(l->path) != 0;
		free(tags);
	}
	if (!job->ask) {
		job->result = musicbrainz_search(job->album, job->artist, job->local_count, &job->releases, &job->count);
	}
	if (!gui_post(search_done, job)) {
		free(job->releases);
		if (!job->manual) {
			free(job->locals);
		}
		free(job);
	}
	return NULL;
}

static void lookup_done(void *arg) {
	lookup_job_t *job = arg;
	busy = false;
	toast_busy_end();
	if (job->result != MB_OK || lv_screen_active() != tagsearch_screen) {
		if (job->result != MB_OK) {
			search_error(job->result);
		}
		lookup_job_free(job);
		return;
	}
	musicbrainz_release_free(&picked);
	picked = job->release;
	memset(&job->release, 0, sizeof(job->release));
	cover_forget();
	cover_jpeg = job->jpeg;
	cover_len = job->jpeg_len;
	cover_pic = job->pic;
	cover_pic.dsc.data = cover_pic.pixels;
	job->jpeg = NULL;
	memset(&job->pic, 0, sizeof(job->pic));
	lookup_job_free(job);
	show_preview();
}

static void *lookup_worker(void *arg) {
	lookup_job_t *job = arg;
	job->result = musicbrainz_release(job->id, &job->release);
	if (job->result == MB_OK &&
		musicbrainz_cover(job->id, COVER_FETCH, &job->jpeg, &job->jpeg_len) == MB_OK) {
		if (!cover_load_image_memory(job->jpeg, job->jpeg_len, COVER_PREVIEW, COVER_PREVIEW, COVER_FIT_CONTAIN,
									 &job->pic)) {
			free(job->jpeg); // not a picture that can be shown: not one to save either
			job->jpeg = NULL;
			job->jpeg_len = 0;
		}
	}
	if (!gui_post(lookup_done, job)) {
		lookup_job_free(job);
	}
	return NULL;
}

static bool start_thread(void *(*fn)(void *), void *job) {
	pthread_t thread;
	if (pthread_create(&thread, NULL, fn, job) != 0) {
		return false;
	}
	pthread_detach(thread);
	busy = true;
	toast_busy_dismissable("tags_searching");
	return true;
}

static void row_clicked_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	if (busy) {
		toast_busy_dismissable("tags_searching");
		return;
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index < 0 || index >= release_count) {
		return;
	}
	lookup_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	snprintf(job->id, sizeof(job->id), "%s", releases[index].id);
	if (!start_thread(lookup_worker, job)) {
		free(job);
	}
}

// Collects the album's files from the library; when the track has no album,
// it alone.
typedef struct {
	local_t *items;
	int count;
} collect_t;

static bool collect_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)name;
	(void)artist;
	collect_t *c = user;
	// A track cut from a CUE sheet is not a file of its own to correct.
	if (!path || !path[0] || strstr(path, "?track=") || c->count >= MAX_LOCAL) {
		return c->count < MAX_LOCAL;
	}
	local_t *l = &c->items[c->count++];
	memset(l, 0, sizeof(*l));
	snprintf(l->path, sizeof(l->path), "%s", path);
	const char *slash = strrchr(path, '/');
	snprintf(l->name, sizeof(l->name), "%.255s", slash ? slash + 1 : path);
	return true;
}

// The indexed files beside `path`, in its folder.
static void collect_folder(const char *path, collect_t *c) {
	char folder[1024];
	snprintf(folder, sizeof(folder), "%s", path);
	char *slash = strrchr(folder, '/');
	if (!slash) {
		return;
	}
	*slash = '\0';
	DIR *dir = opendir(folder);
	if (!dir) {
		return;
	}
	struct dirent *de;
	char child[1300], title[8];
	while ((de = readdir(dir)) != NULL && c->count < MAX_LOCAL) {
		if (de->d_name[0] == '.') {
			continue;
		}
		snprintf(child, sizeof(child), "%s/%s", folder, de->d_name);
		if (library_track_title(child, title, sizeof(title))) {
			collect_cb(NULL, child, NULL, c);
		}
	}
	closedir(dir);
}

// Looks up the album of the file at `path`. `from_player`: opened over the
// player, and back from the page returns there; otherwise to the list it was
// opened from.
static void start_for(const char *path, bool from_player) {
	if (busy) {
		toast_busy_dismissable("tags_searching");
		return;
	}
	if (!path || !path[0] || strstr(path, "?track=")) {
		toast_error("tags_not_local");
		return;
	}
#ifndef HOST_BUILD // the simulator goes out through the computer's network
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	if (wifi.state != WIFI_STATE_CONNECTED) {
		toast_error("tags_no_wifi");
		return;
	}
#endif

	search_job_t *job = calloc(1, sizeof(*job));
	collect_t c = {calloc(MAX_LOCAL, sizeof(local_t)), 0};
	song_metadata_t *tags = malloc(sizeof(*tags));
	if (!job || !c.items || !tags) {
		free(job);
		free(c.items);
		free(tags);
		return;
	}
	char album[256] = "";
	if (library_track_album_value(path, album, sizeof(album)) && album[0]) {
		library_for_each(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, album, collect_cb, &c);
	}
	bool found_self = false;
	for (int i = 0; i < c.count && !found_self; i++) {
		found_self = strcmp(c.items[i].path, path) == 0;
	}
	if (!found_self) {
		// No album in the tags, or one the library files elsewhere: the album
		// is the folder, every indexed file in it.
		c.count = 0;
		collect_folder(path, &c);
		if (c.count == 0) {
			collect_cb(NULL, path, NULL, &c);
		}
	}
	qsort(c.items, (size_t)c.count, sizeof(local_t), path_cmp);

	job->locals = c.items;
	job->local_count = c.count;
	job->from_player = from_player;
	snprintf(job->album_value, sizeof(job->album_value), "%s", album);

	// The album as the tags name it; without one the folder's name, which is
	// how most rips are named.
	metadata_read(path, tags);
	if (tags->album[0]) {
		snprintf(job->album, sizeof(job->album), "%s", tags->album);
	} else {
		// Nothing to search with: the page asks, with the folder's name to
		// start from.
		job->ask = true;
		char folder[1024];
		snprintf(folder, sizeof(folder), "%s", path);
		char *slash = strrchr(folder, '/');
		if (slash) {
			*slash = '\0';
		}
		slash = strrchr(folder, '/');
		snprintf(job->album, sizeof(job->album), "%.255s", slash ? slash + 1 : folder);
	}
	snprintf(job->artist, sizeof(job->artist), "%s", tags->album_artist[0] ? tags->album_artist : tags->artist);
	free(tags);

	if (!start_thread(search_worker, job)) {
		free(job->locals);
		free(job);
	}
}

void tagsearch_start(void) {
	device_state_t state;
	device_state_get(&state);
	if (!player_playing_local_file()) {
		toast_error("tags_not_local");
		return;
	}
	start_for(state.current_file, true);
}

void tagsearch_open_album(const char *path) { start_for(path, false); }

// ---------------------------------------------------------------------------
// rows
// ---------------------------------------------------------------------------

static lv_obj_t *row_base(void) {
	lv_obj_t *row = lv_btn_create(list);
	lv_obj_set_size(row, lv_pct(100), ROW_HEIGHT);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(row, ROW_RADIUS, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 16, 0);
	lv_obj_set_style_pad_ver(row, 10, 0);
	lv_obj_set_style_pad_column(row, 12, 0);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_event_bubble(row, true);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	return row;
}

static lv_obj_t *column(lv_obj_t *row, bool grow) {
	lv_obj_t *col = lv_obj_create(row);
	lv_obj_remove_style_all(col);
	lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	if (grow) {
		lv_obj_set_flex_grow(col, 1);
	}
	lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
	if (!grow) {
		lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	}
	lv_obj_set_style_pad_row(col, 4, 0);
	lv_obj_set_scrollable(col, false);
	lv_obj_set_event_bubble(col, true);
	return col;
}

static lv_obj_t *line(lv_obj_t *parent, const char *text, const lv_font_t *font, bool dim, bool scroll) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, text);
	if (scroll) {
		scrolltext_auto(label);
		lv_obj_set_width(label, lv_pct(100));
		lv_obj_set_height(label, lv_font_get_line_height(font));
	}
	lv_obj_add_style(label, dim ? &theme_style_text_dim : &theme_style_text, 0);
	lv_obj_set_style_text_font(label, font, 0);
	return label;
}

// The row on top that opens the query layer, with what was searched for.
static void query_row_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	query_show();
}

static void add_query_row(void) {
	lv_obj_t *row = row_base();
	lv_obj_add_event_cb(row, query_row_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *names = column(row, true);
	lv_obj_t *head = line(names, tr("tags_search_other"), &font_ui_24, false, true);
	lv_obj_set_style_text_color(head, theme()->accent, 0);
	char asked[600];
	if (query_album[0] && query_artist[0]) {
		snprintf(asked, sizeof(asked), "%s · %s", query_album, query_artist);
	} else {
		snprintf(asked, sizeof(asked), "%s", query_album[0] ? query_album : tr("tags_album_field"));
	}
	line(names, asked, &font_ui_20, true, true);
}

// ---------------------------------------------------------------------------
// the query layer: album and artist typed by hand
// ---------------------------------------------------------------------------

static lv_obj_t *query_layer;
static lv_obj_t *album_field;
static lv_obj_t *artist_field;
static keyboard_t *query_keyboard;

static bool query_open(void) { return query_layer && !lv_obj_is_hidden(query_layer); }

static void query_hide(void) {
	if (query_layer) {
		lv_obj_set_hidden(query_layer, true);
	}
}

static void focus_field(lv_obj_t *field) {
	keyboard_set_field(query_keyboard, field);
	lv_obj_t *fields[2] = {album_field, artist_field};
	for (int i = 0; i < 2; i++) {
		if (fields[i] == field) {
			lv_obj_add_state(fields[i], LV_STATE_FOCUSED);
		} else {
			lv_obj_remove_state(fields[i], LV_STATE_FOCUSED);
		}
		keyboard_show_caret(fields[i], fields[i] == field);
	}
}

static void field_clicked_cb(lv_event_t *e) { focus_field(lv_event_get_target(e)); }

static void query_cancel_cb(lv_event_t *e) {
	(void)e;
	query_hide();
}

static void query_accept_cb(lv_event_t *e) {
	(void)e;
	if (busy) {
		toast_busy_dismissable("tags_searching");
		return;
	}
	const char *album = lv_textarea_get_text(album_field);
	const char *artist = lv_textarea_get_text(artist_field);
	if (!album || !album[0]) {
		toast_error("tags_no_album");
		focus_field(album_field);
		return;
	}
	search_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->manual = true;
	job->local_count = local_count;
	job->has_fixes = has_fixes;
	snprintf(job->album, sizeof(job->album), "%s", album);
	snprintf(job->artist, sizeof(job->artist), "%s", artist ? artist : "");
	query_hide();
	if (!start_thread(search_worker, job)) {
		free(job);
	}
}

static lv_obj_t *query_field(int y, const char *placeholder) {
	gui_config_t *cfg = page_cfg;
	lv_obj_t *field = lv_textarea_create(query_layer);
	lv_textarea_set_one_line(field, true);
	lv_textarea_set_max_length(field, 200);
	lv_textarea_set_placeholder_text(field, tr(placeholder));
	lv_obj_set_size(field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(field, LV_ALIGN_TOP_LEFT, cfg->padding, y);
	lv_obj_add_style(field, &theme_style_card, 0);
	lv_obj_set_style_radius(field, 12, 0);
	lv_obj_set_style_border_width(field, 0, 0);
	lv_obj_set_style_shadow_width(field, 0, 0);
	lv_obj_set_style_pad_all(field, 14, 0);
	lv_obj_set_style_text_font(field, &font_ui_24, 0);
	keyboard_style_caret(field);
	lv_obj_add_event_cb(field, field_clicked_cb, LV_EVENT_CLICKED, NULL);
	return field;
}

// Built the first time it is wanted: most visits never type anything.
static void query_build(void) {
	gui_config_t *cfg = page_cfg;
	query_layer = lv_obj_create(tagsearch_screen);
	lv_obj_set_size(query_layer, cfg->screen_width, cfg->screen_height);
	lv_obj_align(query_layer, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_obj_add_style(query_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(query_layer, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(query_layer, 0, 0);
	lv_obj_set_style_radius(query_layer, 0, 0);
	lv_obj_set_style_pad_all(query_layer, 0, 0);
	lv_obj_set_scrollable(query_layer, false);

	int top = cfg->padding + cfg->top_bar_height;
	// Between the left margin's button room and the close button: a title
	// longer than that (a wider skin font, a longer language) scrolls inside
	// it rather than running under the X.
	int heading_x = cfg->padding + 56 + 14;
	lv_obj_t *heading = lv_label_create(query_layer);
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_style_text_font(heading, &font_ui_24, 0);
	lv_obj_set_width(heading, cfg->screen_width - heading_x - cfg->padding - 56 - 8);
	scrolltext_apply(heading);
	scrolltext_set(heading, tr("tags_search_title"));
	lv_obj_align(heading, LV_ALIGN_TOP_LEFT, heading_x, top + 10);

	lv_obj_t *cancel = lv_btn_create(query_layer);
	lv_obj_set_size(cancel, 56, 56);
	lv_obj_align(cancel, LV_ALIGN_TOP_RIGHT, -cfg->padding, top);
	lv_obj_set_style_bg_opa(cancel, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(cancel, 0, 0);
	lv_obj_set_style_shadow_width(cancel, 0, 0);
	lv_obj_set_style_pad_all(cancel, 0, 0);
	lv_obj_add_event_cb(cancel, query_cancel_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *cancel_icon = lv_image_create(cancel);
	lv_image_set_src(cancel_icon, &icon_close);
	lv_obj_add_style(cancel_icon, &theme_style_icon, 0);
	lv_obj_center(cancel_icon);

	album_field = query_field(top + 60, "tags_album_field");
	artist_field = query_field(top + 60 + 72, "tags_artist_field");
	query_keyboard = keyboard_create(query_layer, cfg->screen_width, 316, album_field, &icon_search, NULL,
									 query_accept_cb, NULL);
	lv_obj_set_hidden(query_layer, true);
}

static void query_show(void) {
	if (!query_layer) {
		query_build();
	}
	lv_textarea_set_text(album_field, query_album);
	lv_textarea_set_text(artist_field, query_artist);
	keyboard_reset(query_keyboard);
	focus_field(album_field);
	lv_obj_set_hidden(query_layer, false);
	lv_obj_move_foreground(query_layer);
}

static void add_restore_row(void) {
	lv_obj_t *row = row_base();
	lv_obj_add_event_cb(row, restore_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *names = column(row, true);
	lv_obj_t *head = line(names, tr("tags_restore"), &font_ui_24, false, true);
	lv_obj_set_style_text_color(head, theme()->accent, 0);
	line(names, tr("tags_restore_note"), &font_ui_20, true, true);
}

static void add_row(int index) {
	const mb_release_t *r = &releases[index];
	lv_obj_t *row = row_base();
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);

	// The album, then who, when, how many tracks and on what, in one line.
	lv_obj_t *names = column(row, true);
	line(names, r->title[0] ? r->title : "-", &font_ui_24, false, true);

	char tracks[32];
	snprintf(tracks, sizeof(tracks), tr("tags_tracks"), r->tracks);
	char facts[400];
	int n = snprintf(facts, sizeof(facts), "%s", r->artist);
	if (r->year > 0) {
		n += snprintf(facts + n, sizeof(facts) - (size_t)n, " · %d", r->year);
	}
	n += snprintf(facts + n, sizeof(facts) - (size_t)n, " · %s", tracks);
	if (r->format[0] && n < (int)sizeof(facts)) {
		n += snprintf(facts + n, sizeof(facts) - (size_t)n, " · %s", r->format);
	}
	if (r->country[0] && n < (int)sizeof(facts)) {
		snprintf(facts + n, sizeof(facts) - (size_t)n, " · %s", r->country);
	}
	line(names, facts, &font_ui_20, true, true);
}

// Left, whichever way: what was found goes.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	query_hide();
	show_list();
	lv_obj_clean(list);
	free(releases);
	releases = NULL;
	release_count = 0;
	musicbrainz_release_free(&picked);
	cover_forget();
	free(match);
	match = NULL;
	free(locals);
	locals = NULL;
	local_count = 0;
}

void tagsearch_init(gui_config_t *cfg) {
	page_cfg = cfg;
	lv_obj_add_style(tagsearch_screen, &theme_style_screen, 0);
	title_label = settingsrow_title(tagsearch_screen, cfg, "tags_results");
	settingsrow_title_corner_slots(title_label, cfg, 0);

	int content_top = settingsrow_content_top(cfg);
	int height = cfg->screen_height - content_top;

	list = lv_obj_create(tagsearch_screen);
	lv_obj_set_size(list, lv_pct(100), height);
	lv_obj_align(list, LV_ALIGN_TOP_LEFT, 0, content_top);
	lv_obj_set_style_bg_opa(list, 0, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_radius(list, 0, 0);
	lv_obj_set_style_pad_hor(list, cfg->padding, 0);
	lv_obj_set_style_pad_top(list, 0, 0);
	lv_obj_set_style_pad_bottom(list, cfg->padding, 0);
	lv_obj_set_style_pad_gap(list, 8, 0);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_event_bubble(list, true);
	switcher_attach_back_gesture(list);

	int bar_h = APPLY_H + 2 * cfg->padding;
	preview = lv_obj_create(tagsearch_screen);
	lv_obj_set_size(preview, lv_pct(100), height - bar_h);
	lv_obj_align(preview, LV_ALIGN_TOP_LEFT, 0, content_top);
	lv_obj_set_style_bg_opa(preview, 0, 0);
	lv_obj_set_style_border_width(preview, 0, 0);
	lv_obj_set_style_radius(preview, 0, 0);
	lv_obj_set_style_pad_hor(preview, cfg->padding, 0);
	lv_obj_set_style_pad_ver(preview, 0, 0);
	lv_obj_set_scroll_dir(preview, LV_DIR_VER);
	lv_obj_set_event_bubble(preview, true);
	switcher_attach_back_gesture(preview);

	lv_obj_set_flex_flow(preview, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(preview, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(preview, 10, 0);

	preview_cover = lv_image_create(preview);
	lv_obj_set_size(preview_cover, COVER_PREVIEW, COVER_PREVIEW);
	lv_image_set_inner_align(preview_cover, LV_IMAGE_ALIGN_CENTER);
	lv_obj_set_style_radius(preview_cover, 10, 0);
	lv_obj_set_style_clip_corner(preview_cover, true, 0);
	lv_obj_set_hidden(preview_cover, true);

	preview_cover_note = lv_label_create(preview);
	lv_obj_set_width(preview_cover_note, lv_pct(100));
	lv_obj_add_style(preview_cover_note, &theme_style_text, 0);
	lv_obj_set_style_text_font(preview_cover_note, &font_ui_20, 0);
	lv_obj_set_style_text_opa(preview_cover_note, LV_OPA_60, 0);
	lv_label_set_text(preview_cover_note, "");
	lv_obj_set_hidden(preview_cover_note, true);

	preview_text = lv_label_create(preview);
	lv_label_set_long_mode(preview_text, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(preview_text, lv_pct(100));
	lv_obj_set_style_text_line_space(preview_text, 6, 0);
	lv_obj_add_style(preview_text, &theme_style_text, 0);
	lv_obj_set_style_text_font(preview_text, &font_ui_24, 0);
	lv_label_set_text(preview_text, "");

	apply_bar = lv_obj_create(tagsearch_screen);
	lv_obj_remove_style_all(apply_bar);
	lv_obj_set_size(apply_bar, lv_pct(100), bar_h);
	lv_obj_align(apply_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_scrollable(apply_bar, false);

	// The cover alone, left of Apply (which saves it too).
	cover_only_btn = lv_btn_create(apply_bar);
	lv_obj_set_size(cover_only_btn, COVER_ONLY_W, APPLY_H);
	lv_obj_align(cover_only_btn, LV_ALIGN_LEFT_MID, cfg->padding, 0);
	lv_obj_add_style(cover_only_btn, &theme_style_card, 0);
	lv_obj_add_style(cover_only_btn, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(cover_only_btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(cover_only_btn, 0, 0);
	lv_obj_set_style_shadow_width(cover_only_btn, 0, 0);
	lv_obj_add_event_cb(cover_only_btn, cover_only_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *cover_only_label = lv_label_create(cover_only_btn);
	lv_label_set_text(cover_only_label, tr("tags_cover_only"));
	lv_obj_add_style(cover_only_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(cover_only_label, &font_ui_22, 0);
	lv_obj_center(cover_only_label);
	lv_obj_set_hidden(cover_only_btn, true);

	lv_obj_t *apply = lv_btn_create(apply_bar);
	apply_btn = apply;
	lv_obj_set_size(apply, cfg->screen_width - 3 * cfg->padding - COVER_ONLY_W > APPLY_W
							   ? APPLY_W
							   : cfg->screen_width - 3 * cfg->padding - COVER_ONLY_W,
					APPLY_H);
	lv_obj_center(apply);
	lv_obj_add_style(apply, &theme_style_card, 0);
	lv_obj_add_style(apply, &theme_style_accent_bg, 0);
	lv_obj_add_style(apply, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(apply, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(apply, 0, 0);
	lv_obj_set_style_shadow_width(apply, 0, 0);
	lv_obj_add_event_cb(apply, apply_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *apply_label = lv_label_create(apply);
	lv_label_set_text(apply_label, tr("tags_apply"));
	lv_obj_set_style_text_font(apply_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(apply_label, lv_color_white(), 0);
	lv_obj_center(apply_label);

	show_list();

	switcher_set_back_guard(tagsearch_screen, back_guard);
	switcher_set_back_guard_peek(tagsearch_screen, back_peek);
	lv_obj_add_event_cb(tagsearch_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
