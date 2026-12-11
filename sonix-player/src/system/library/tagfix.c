#include "tagfix.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/core/config.h"

#define TAGFIX_FILE "tag_fixes.txt"
#define TAGFIX_HEADER "# sonix tag fixes 1"
#define TAGFIX_FIELDS 9

typedef struct {
	char *key; // the path from the card's root on, see key_of()
	char *title;
	char *artist;
	char *album_artist;
	char *album;
	int year;
	int track_number;
	int disc_number;
	char *release_id;
} entry_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static entry_t *entries; // sorted by key
static int entry_count;
static int entry_capacity;
static bool loaded;

// The card is mounted under more than one name on these players, and the
// library follows it when it moves (see CARD_ROOT_NAMES in library.c). A
// correction is kept under the part of the path after the card's root, so it
// still finds its track under the other name.
static const char *key_of(const char *path) {
	const char *at = strstr(path, "/mnt/sd_0/");
	return at ? at + strlen("/mnt/sd_0/") : path;
}

static void file_path(char *out, size_t size) {
	const char *cfg = config_path();
	const char *slash = cfg ? strrchr(cfg, '/') : NULL;
	if (slash) {
		snprintf(out, size, "%.*s/%s", (int)(slash - cfg), cfg, TAGFIX_FILE);
	} else {
		snprintf(out, size, "%s", TAGFIX_FILE);
	}
}

static char *dup_or_null(const char *s) { return s && s[0] ? strdup(s) : NULL; }

static void entry_free(entry_t *e) {
	free(e->key);
	free(e->title);
	free(e->artist);
	free(e->album_artist);
	free(e->album);
	free(e->release_id);
	memset(e, 0, sizeof(*e));
}

// The slot of `key`, or where it would go (as ~slot) when it is not there.
static int find(const char *key) {
	int lo = 0, hi = entry_count - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		int c = strcmp(entries[mid].key, key);
		if (c == 0) {
			return mid;
		}
		if (c < 0) {
			lo = mid + 1;
		} else {
			hi = mid - 1;
		}
	}
	return ~lo;
}

// Takes ownership of `e`. Replaces an entry with the same key.
static bool put(entry_t *e) {
	int slot = find(e->key);
	if (slot >= 0) {
		entry_free(&entries[slot]);
		entries[slot] = *e;
		return true;
	}
	slot = ~slot;
	if (entry_count == entry_capacity) {
		int grown = entry_capacity ? entry_capacity * 2 : 64;
		entry_t *bigger = realloc(entries, (size_t)grown * sizeof(*bigger));
		if (!bigger) {
			entry_free(e);
			return false;
		}
		entries = bigger;
		entry_capacity = grown;
	}
	memmove(&entries[slot + 1], &entries[slot], (size_t)(entry_count - slot) * sizeof(*entries));
	entries[slot] = *e;
	entry_count++;
	return true;
}

static void drop(int slot) {
	entry_free(&entries[slot]);
	memmove(&entries[slot], &entries[slot + 1], (size_t)(entry_count - slot - 1) * sizeof(*entries));
	entry_count--;
}

// A field of a line, with "\t", "\n" and "\\" turned back into what they stand
// for. Unescapes in place.
static void unescape(char *s) {
	char *w = s;
	for (char *r = s; *r; r++) {
		if (*r == '\\' && r[1]) {
			r++;
			*w++ = *r == 't' ? '\t' : *r == 'n' ? '\n' : *r;
		} else {
			*w++ = *r;
		}
	}
	*w = '\0';
}

static void write_field(FILE *f, const char *s) {
	for (; s && *s; s++) {
		if (*s == '\t') {
			fputs("\\t", f);
		} else if (*s == '\n') {
			fputs("\\n", f);
		} else if (*s == '\\') {
			fputs("\\\\", f);
		} else if (*s != '\r') {
			fputc(*s, f);
		}
	}
}

static void parse_line(char *line) {
	char *field[TAGFIX_FIELDS] = {0};
	int n = 0;
	char *p = line;
	while (n < TAGFIX_FIELDS) {
		field[n++] = p;
		char *tab = strchr(p, '\t');
		if (!tab) {
			break;
		}
		*tab = '\0';
		p = tab + 1;
	}
	if (n < TAGFIX_FIELDS || !field[0][0]) {
		return;
	}
	for (int i = 0; i < n; i++) {
		unescape(field[i]);
	}
	entry_t e = {0};
	e.key = strdup(field[0]);
	e.title = dup_or_null(field[1]);
	e.artist = dup_or_null(field[2]);
	e.album_artist = dup_or_null(field[3]);
	e.album = dup_or_null(field[4]);
	e.year = atoi(field[5]);
	e.track_number = atoi(field[6]);
	e.disc_number = atoi(field[7]);
	e.release_id = dup_or_null(field[8]);
	if (e.key) {
		put(&e);
	} else {
		entry_free(&e);
	}
}

// With `lock` held. Reads the file once; a missing file is no corrections.
static void load_locked(void) {
	if (loaded || !config_path()) {
		return;
	}
	loaded = true;
	char path[512];
	file_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}
	char *line = NULL;
	size_t cap = 0;
	ssize_t len;
	while ((len = getline(&line, &cap, f)) >= 0) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] && line[0] != '#') {
			parse_line(line);
		}
	}
	free(line);
	fclose(f);
	fprintf(stderr, "tagfix: %d corrected track(s)\n", entry_count);
}

// With `lock` held. Through a temporary file and a rename, so a pulled card
// leaves either list whole.
static bool save_locked(void) {
	char path[512], tmp[520];
	file_path(path, sizeof(path));
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if (entry_count == 0) {
		return unlink(path) == 0 || errno == ENOENT;
	}
	FILE *f = fopen(tmp, "w");
	if (!f) {
		fprintf(stderr, "tagfix: cannot write %s: %s\n", tmp, strerror(errno));
		return false;
	}
	fprintf(f, "%s\n", TAGFIX_HEADER);
	for (int i = 0; i < entry_count; i++) {
		const entry_t *e = &entries[i];
		write_field(f, e->key);
		fputc('\t', f);
		write_field(f, e->title);
		fputc('\t', f);
		write_field(f, e->artist);
		fputc('\t', f);
		write_field(f, e->album_artist);
		fputc('\t', f);
		write_field(f, e->album);
		fprintf(f, "\t%d\t%d\t%d\t", e->year, e->track_number, e->disc_number);
		write_field(f, e->release_id);
		fputc('\n', f);
	}
	bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0) {
		fprintf(stderr, "tagfix: cannot write %s\n", path);
		unlink(tmp);
		return false;
	}
	return true;
}

static void reload_locked(void) {
	for (int i = 0; i < entry_count; i++) {
		entry_free(&entries[i]);
	}
	entry_count = 0;
	loaded = false;
	load_locked();
}

void tagfix_apply(const char *path, song_metadata_t *tags) {
	if (!path || !tags) {
		return;
	}
	pthread_mutex_lock(&lock);
	load_locked();
	int slot = entry_count > 0 ? find(key_of(path)) : -1;
	if (slot >= 0) {
		const entry_t *e = &entries[slot];
		if (e->title) {
			snprintf(tags->title, sizeof(tags->title), "%s", e->title);
		}
		if (e->artist) {
			snprintf(tags->artist, sizeof(tags->artist), "%s", e->artist);
		}
		if (e->album_artist) {
			snprintf(tags->album_artist, sizeof(tags->album_artist), "%s", e->album_artist);
		}
		if (e->album) {
			snprintf(tags->album, sizeof(tags->album), "%s", e->album);
		}
		if (e->year > 0) {
			tags->year = e->year;
		}
		if (e->track_number > 0) {
			tags->track_number = e->track_number;
		}
		if (e->disc_number > 0) {
			tags->disc_number = e->disc_number;
		}
		tags->has_tags = true;
	}
	pthread_mutex_unlock(&lock);
}

bool tagfix_has(const char *path) {
	if (!path) {
		return false;
	}
	pthread_mutex_lock(&lock);
	load_locked();
	bool has = entry_count > 0 && find(key_of(path)) >= 0;
	pthread_mutex_unlock(&lock);
	return has;
}

bool tagfix_set_many(const char *const *paths, const tagfix_t *fixes, int count) {
	pthread_mutex_lock(&lock);
	load_locked();
	for (int i = 0; i < count; i++) {
		entry_t e = {0};
		e.key = strdup(key_of(paths[i]));
		e.title = dup_or_null(fixes[i].title);
		e.artist = dup_or_null(fixes[i].artist);
		e.album_artist = dup_or_null(fixes[i].album_artist);
		e.album = dup_or_null(fixes[i].album);
		e.year = fixes[i].year;
		e.track_number = fixes[i].track_number;
		e.disc_number = fixes[i].disc_number;
		e.release_id = dup_or_null(fixes[i].release_id);
		if (e.key) {
			put(&e);
		}
	}
	bool ok = save_locked();
	if (!ok) {
		reload_locked(); // back to what the card holds
	}
	pthread_mutex_unlock(&lock);
	return ok;
}

bool tagfix_remove_many(const char *const *paths, int count) {
	pthread_mutex_lock(&lock);
	load_locked();
	bool changed = false;
	for (int i = 0; i < count; i++) {
		int slot = entry_count > 0 ? find(key_of(paths[i])) : -1;
		if (slot >= 0) {
			drop(slot);
			changed = true;
		}
	}
	bool ok = !changed || save_locked();
	if (!ok) {
		reload_locked();
	}
	pthread_mutex_unlock(&lock);
	return ok;
}
