#include "streamcache_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/decode/growfile.h"

void streamcache_store_set_root(streamcache_store_t *store, const char *sd_root, const char *subdir) {
	if (!sd_root || !*sd_root) {
		store->dir[0] = '\0';
		return;
	}
	snprintf(store->dir, sizeof(store->dir), "%s/%s", sd_root, subdir);
}

bool streamcache_store_ready(const streamcache_store_t *store) { return store->dir[0] != '\0'; }

const char *streamcache_store_dir(const streamcache_store_t *store) {
	return store->dir[0] ? store->dir : NULL;
}

bool streamcache_store_owns(const streamcache_store_t *store, const char *path) {
	return path && store->dir[0] && strncmp(path, store->dir, strlen(store->dir)) == 0;
}

bool streamcache_store_ensure_dir(streamcache_store_t *store) {
	if (!streamcache_store_ready(store)) {
		return false;
	}

	char path[STREAMCACHE_PATH_MAX];
	snprintf(path, sizeof(path), "%s", store->dir);
	for (char *p = path + 1; *p; p++) {
		if (*p != '/') {
			continue;
		}
		*p = '\0';
		mkdir(path, 0777);
		*p = '/';
	}
	if (mkdir(path, 0777) != 0 && errno != EEXIST) {
		fprintf(stderr, "%s: cannot create %s: %s\n", store->label, path, strerror(errno));
		return false;
	}
	return true;
}

void streamcache_store_path(const streamcache_store_t *store, const char *id_text, const char *ext, char *out,
			    size_t size) {
	if (!out || size == 0) {
		return;
	}
	if (!streamcache_store_ready(store)) {
		out[0] = '\0';
		return;
	}
	// The directory part is bounded so the file name always fits: a path
	// truncated halfway would silently open (or delete) something elsewhere.
	snprintf(out, size, "%.400s/%.47s.%.16s", store->dir, id_text, ext);
}

void streamcache_store_marker_path(const char *path, char *out, size_t size) {
	snprintf(out, size, "%.500s.incompleto", path);
}

bool streamcache_store_have_file(const char *path, char *out, size_t size) {
	char marker[544];
	streamcache_store_marker_path(path, marker, sizeof(marker));
	struct stat unused;
	if (stat(marker, &unused) == 0) {
		return false; // still coming down
	}
	struct stat st;
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
		return false;
	}
	if (out && size) {
		snprintf(out, size, "%.500s", path);
	}
	return true;
}

// ---------------------------------------------------------------------------
// measuring and pruning
// ---------------------------------------------------------------------------

static int scan(streamcache_store_t *store, streamcache_entry_t *out, int max, long long *total_out) {
	long long total = 0;
	int count = 0;

	DIR *d = opendir(store->dir);
	if (!d) {
		if (total_out) {
			*total_out = 0;
		}
		return 0;
	}

	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char path[640];
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", store->dir, e->d_name) >= sizeof(path)) {
			continue;
		}
		struct stat st;
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
			continue;
		}
		total += st.st_size;

		// What is coming down right now is not prunable, nor are its sidecar
		// files: the comparison is on the name without extension, so
		// "101.flac", "101.flac.tags" and "101.jpg" are all protected while
		// "101.flac" grows.
		char stem[640];
		snprintf(stem, sizeof(stem), "%.500s/%.63s", store->dir, e->d_name);
		char *dot = strrchr(stem + strlen(store->dir) + 1, '.');
		if (dot) {
			*dot = '\0';
		}
		if (growfile_prefix_is_growing(stem)) {
			continue;
		}
		if (out && count < max && strlen(e->d_name) < sizeof(out[0].name)) {
			snprintf(out[count].name, sizeof(out[count].name), "%.63s", e->d_name);
			out[count].size = (long long)st.st_size;
			out[count].atime = (long long)st.st_atime;
			count++;
		}
	}
	closedir(d);

	if (total_out) {
		*total_out = total;
	}
	return count;
}

long long streamcache_store_bytes(streamcache_store_t *store) {
	if (!streamcache_store_ready(store)) {
		return 0;
	}
	long long total = 0;
	scan(store, NULL, 0, &total);
	return total;
}

#define PRUNE_MAX_ENTRIES 512

// Drops the least listened to until the cache fits again. Ordered by last
// access, not creation: an album downloaded a month ago but replayed yesterday
// should stay, one downloaded yesterday and never replayed can go.
void streamcache_store_prune(streamcache_store_t *store, long long keep_room_for) {
	// Borrowed for the length of the pass and given straight back: this runs
	// only when a download is about to overflow the cache, so forty kilobytes
	// are not worth holding for the life of the player.
	streamcache_entry_t *entries = malloc(sizeof(*entries) * PRUNE_MAX_ENTRIES);
	if (!entries) {
		return; // nothing is deleted, and the ceiling is checked again next time
	}

	long long total = 0;
	int count = scan(store, entries, PRUNE_MAX_ENTRIES, &total);
	if (total + keep_room_for <= store->max_bytes) {
		free(entries);
		return;
	}

	// Selection sort: at most 512 entries, and only occasionally.
	for (int i = 0; i < count; i++) {
		int oldest = i;
		for (int k = i + 1; k < count; k++) {
			if (entries[k].atime < entries[oldest].atime) {
				oldest = k;
			}
		}
		streamcache_entry_t tmp = entries[i];
		entries[i] = entries[oldest];
		entries[oldest] = tmp;
	}

	for (int i = 0; i < count && total + keep_room_for > store->max_bytes; i++) {
		char path[640];
		snprintf(path, sizeof(path), "%.500s/%.63s", store->dir, entries[i].name);
		if (remove(path) == 0) {
			total -= entries[i].size;
			printf("%s: removed %s (%lld KB)\n", store->label, entries[i].name, entries[i].size / 1024);
		}
	}

	free(entries);
}

// ---------------------------------------------------------------------------
// protected and recent rings
// ---------------------------------------------------------------------------

void streamcache_store_set_protected(streamcache_store_t *store, const char *const *paths, int count) {
	pthread_mutex_lock(&store->protected_lock);
	store->protected_count = 0;
	for (int i = 0; i < count && store->protected_count < STREAMCACHE_PROTECTED_MAX; i++) {
		if (paths[i] && paths[i][0]) {
			snprintf(store->protected_paths[store->protected_count++], STREAMCACHE_PATH_MAX, "%s", paths[i]);
		}
	}
	pthread_mutex_unlock(&store->protected_lock);
}

// True when `stem` (the name without extension) belongs to one of the
// protected tracks or to one of its sidecar files.
static bool is_protected_stem(streamcache_store_t *store, const char *stem) {
	size_t len = strlen(stem);
	pthread_mutex_lock(&store->protected_lock);
	bool match = false;
	for (int i = 0; i < store->protected_count && !match; i++) {
		match = strncmp(store->protected_paths[i], stem, len) == 0;
	}
	pthread_mutex_unlock(&store->protected_lock);
	return match;
}

static bool is_recent_stem(streamcache_store_t *store, const char *stem) {
	size_t len = strlen(stem);
	pthread_mutex_lock(&store->recent_lock);
	bool match = false;
	for (int i = 0; i < STREAMCACHE_RECENT_MAX && !match; i++) {
		match = store->recent_paths[i][0] && strncmp(store->recent_paths[i], stem, len) == 0;
	}
	pthread_mutex_unlock(&store->recent_lock);
	return match;
}

// `keep_playing` spares what is coming down right now (and its sidecar files).
// The periodic clear needs it because it happens while something is playing; a
// clear the user asked for takes everything.
static void clear_files(streamcache_store_t *store, bool keep_playing) {
	if (!streamcache_store_ready(store)) {
		return;
	}
	DIR *d = opendir(store->dir);
	if (!d) {
		return;
	}
	int removed = 0;
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char path[640];
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", store->dir, e->d_name) >= sizeof(path)) {
			continue;
		}
		if (keep_playing) {
			char stem[640];
			snprintf(stem, sizeof(stem), "%.500s/%.63s", store->dir, e->d_name);
			char *dot = strrchr(stem + strlen(store->dir) + 1, '.');
			if (dot) {
				*dot = '\0';
			}
			if (growfile_prefix_is_growing(stem) || is_protected_stem(store, stem) ||
			    is_recent_stem(store, stem)) {
				continue;
			}
		}
		if (remove(path) == 0) {
			removed++;
		}
	}
	closedir(d);
	printf("%s: cleared (%d files)\n", store->label, removed);
}

void streamcache_store_clear(streamcache_store_t *store, bool keep_playing) { clear_files(store, keep_playing); }

void streamcache_store_note_played(streamcache_store_t *store, const char *path) {
	if (!streamcache_store_ready(store)) {
		return;
	}

	if (path && path[0]) {
		pthread_mutex_lock(&store->recent_lock);
		snprintf(store->recent_paths[store->recent_next], STREAMCACHE_PATH_MAX, "%s", path);
		store->recent_next = (store->recent_next + 1) % STREAMCACHE_RECENT_MAX;
		pthread_mutex_unlock(&store->recent_lock);
	}

	store->played_since_clear++;
	if (store->played_since_clear < store->clear_every) {
		return;
	}
	store->played_since_clear = 0;
	printf("%s: %d tracks since the last sweep, cleaning up\n", store->label, store->clear_every);
	clear_files(store, true);
}

// Cover art lives in a sibling directory of the tracks and has the same
// lifetime: transient data that must not survive a power cycle. The path is
// derived from the track directory rather than asked of the GUI, so every exit
// path (shutdown, restart, update, factory reset) clears both with one call.
static void clear_art_files(streamcache_store_t *store) {
	if (!store->art_name || !streamcache_store_ready(store)) {
		return;
	}
	char art[sizeof(store->dir) + 16];
	snprintf(art, sizeof(art), "%s", store->dir);
	char *slash = strrchr(art, '/');
	if (!slash) {
		return;
	}
	snprintf(slash + 1, sizeof(art) - (size_t)(slash + 1 - art), "%s", store->art_name);

	DIR *d = opendir(art);
	if (!d) {
		return;
	}
	int removed = 0;
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char path[sizeof(art) + 300];
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", art, e->d_name) >= sizeof(path)) {
			continue;
		}
		if (remove(path) == 0) {
			removed++;
		}
	}
	closedir(d);
	printf("%s: covers cleared (%d files)\n", store->label, removed);
}

void streamcache_store_clear_on_exit(streamcache_store_t *store) {
	if (!streamcache_store_ready(store)) {
		return;
	}
	printf("%s: shutting down, clearing the cache\n", store->label);
	clear_files(store, false);
	clear_art_files(store);
}

// Reads one key back out of the tags sidecar. Returns false when it is absent.
bool streamcache_store_read_tag(const char *path, const char *key, char *out, size_t size) {
	if (!out || size == 0) {
		return false;
	}
	out[0] = '\0';

	char tags[544];
	snprintf(tags, sizeof(tags), "%.500s.tags", path);
	FILE *f = fopen(tags, "r");
	if (!f) {
		return false;
	}

	size_t key_len = strlen(key);
	char line[512];
	bool found = false;
	while (!found && fgets(line, sizeof(line), f)) {
		if (strncmp(line, key, key_len) != 0 || line[key_len] != '=') {
			continue;
		}
		char *value = line + key_len + 1;
		char *end = value + strlen(value);
		while (end > value && (end[-1] == '\n' || end[-1] == '\r')) {
			*--end = '\0';
		}
		snprintf(out, size, "%s", value);
		found = out[0] != '\0';
	}
	fclose(f);
	return found;
}
