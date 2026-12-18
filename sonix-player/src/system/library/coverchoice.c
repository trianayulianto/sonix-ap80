#include "coverchoice.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "src/system/core/config.h"

#define CHOICE_FILE "cover_choices.txt"
#define CHOICE_HEADER "# sonix cover choices 1"
#define COVER_NAME "cover.jpg"
#define OLD_COVER_NAME "cover.old.jpg"
#define MAX_CHOICES 4096

typedef struct {
	char *key; // the folder from the card's root on, see key_of()
	long epoch;
} choice_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static choice_t *choices;
static int choice_count;
static bool loaded;

// As in tagfix.c: the card is mounted under more than one name, so a folder is
// kept by the part of its path after the card's root.
static const char *key_of(const char *path) {
	const char *at = strstr(path, "/mnt/sd_0/");
	return at ? at + strlen("/mnt/sd_0/") : path;
}

static void file_path(char *out, size_t size) {
	const char *cfg = config_path();
	const char *slash = cfg ? strrchr(cfg, '/') : NULL;
	if (slash) {
		snprintf(out, size, "%.*s/%s", (int)(slash - cfg), cfg, CHOICE_FILE);
	} else {
		snprintf(out, size, "%s", CHOICE_FILE);
	}
}

// The folder of a track: everything before its last '/'. A track of a CUE
// sheet ("x.cue?track=3") lives in the sheet's folder all the same.
static bool dir_of(const char *track_path, char *out, size_t size) {
	const char *slash = track_path ? strrchr(track_path, '/') : NULL;
	if (!slash || slash == track_path || (size_t)(slash - track_path) >= size) {
		return false;
	}
	memcpy(out, track_path, (size_t)(slash - track_path));
	out[slash - track_path] = '\0';
	return true;
}

static int find_locked(const char *key) {
	for (int i = 0; i < choice_count; i++) {
		if (strcmp(choices[i].key, key) == 0) {
			return i;
		}
	}
	return -1;
}

static void load_locked(void) {
	if (loaded || !config_path()) {
		return;
	}
	loaded = true;
	char path[1024];
	file_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}
	char line[1200];
	while (fgets(line, sizeof(line), f) && choice_count < MAX_CHOICES) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '#' || !line[0]) {
			continue;
		}
		char *tab = strchr(line, '\t');
		if (!tab || !tab[1]) {
			continue;
		}
		*tab = '\0';
		long epoch = strtol(line, NULL, 10);
		choice_t *grown = realloc(choices, sizeof(*choices) * (size_t)(choice_count + 1));
		if (!grown) {
			break;
		}
		choices = grown;
		choices[choice_count].key = strdup(tab + 1);
		choices[choice_count].epoch = epoch > 0 ? epoch : 1;
		if (choices[choice_count].key) {
			choice_count++;
		}
	}
	fclose(f);
}

static bool write_locked(void) {
	char path[1024], tmp[1100];
	file_path(path, sizeof(path));
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "w");
	if (!f) {
		return false;
	}
	fprintf(f, "%s\n", CHOICE_HEADER);
	for (int i = 0; i < choice_count; i++) {
		fprintf(f, "%ld\t%s\n", choices[i].epoch, choices[i].key);
	}
	bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0) {
		unlink(tmp);
		return false;
	}
	return true;
}

long coverchoice_epoch(const char *track_path) {
	char dir[1024];
	if (!dir_of(track_path, dir, sizeof(dir))) {
		return 0;
	}
	pthread_mutex_lock(&lock);
	load_locked();
	long epoch = 0;
	if (choice_count) {
		int i = find_locked(key_of(dir));
		epoch = i >= 0 ? choices[i].epoch : 0;
	}
	pthread_mutex_unlock(&lock);
	return epoch;
}

static bool exists(const char *path) {
	struct stat st;
	return stat(path, &st) == 0;
}

static bool write_whole(const char *path, const void *data, size_t size) {
	FILE *f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	bool ok = fwrite(data, 1, size, f) == size && fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		unlink(path);
	}
	return ok;
}

// The distinct folders of a list of tracks, in the order met.
static int folders_of(const char *const *paths, int count, char (*out)[1024], int max) {
	int n = 0;
	for (int i = 0; i < count && n < max; i++) {
		char dir[1024];
		if (!dir_of(paths[i], dir, sizeof(dir))) {
			continue;
		}
		bool seen = false;
		for (int k = 0; k < n && !seen; k++) {
			seen = strcmp(out[k], dir) == 0;
		}
		if (!seen) {
			snprintf(out[n++], sizeof(out[0]), "%s", dir);
		}
	}
	return n;
}

#define MAX_FOLDERS 16 // a record spread wider than this is not one record

bool coverchoice_save(const char *const *track_paths, int count, const void *jpeg, size_t size) {
	if (!jpeg || !size) {
		return false;
	}
	char (*dirs)[1024] = malloc(sizeof(*dirs) * MAX_FOLDERS);
	if (!dirs) {
		return false;
	}
	int n = folders_of(track_paths, count, dirs, MAX_FOLDERS);
	int saved = 0;
	pthread_mutex_lock(&lock);
	load_locked();
	long now = (long)time(NULL);
	for (int d = 0; d < n; d++) {
		char cover[1100], old[1100], part[1100];
		snprintf(cover, sizeof(cover), "%s/%s", dirs[d], COVER_NAME);
		snprintf(old, sizeof(old), "%s/%s", dirs[d], OLD_COVER_NAME);
		snprintf(part, sizeof(part), "%s/.%s.part", dirs[d], COVER_NAME);
		int i = find_locked(key_of(dirs[d]));
		if (!write_whole(part, jpeg, size)) {
			fprintf(stderr, "coverchoice: cannot write %s: %s\n", part, strerror(errno));
			continue;
		}
		// The folder's own cover is kept the first time only: a second choice
		// replaces the first one's picture, not the original.
		if (i < 0 && exists(cover) && !exists(old) && rename(cover, old) != 0) {
			unlink(part);
			continue;
		}
		if (rename(part, cover) != 0) {
			unlink(part);
			continue;
		}
		if (i < 0) {
			choice_t *grown = realloc(choices, sizeof(*choices) * (size_t)(choice_count + 1));
			char *key = strdup(key_of(dirs[d]));
			if (!grown || !key) {
				free(key);
				if (grown) {
					choices = grown;
				}
				continue;
			}
			choices = grown;
			i = choice_count++;
			choices[i].key = key;
			choices[i].epoch = 0;
		}
		// Newer than any choice before it, even within one second.
		choices[i].epoch = now > choices[i].epoch ? now : choices[i].epoch + 1;
		saved++;
	}
	bool ok = saved > 0 && write_locked();
	pthread_mutex_unlock(&lock);
	free(dirs);
	return ok;
}

bool coverchoice_remove(const char *const *track_paths, int count) {
	char (*dirs)[1024] = malloc(sizeof(*dirs) * MAX_FOLDERS);
	if (!dirs) {
		return false;
	}
	int n = folders_of(track_paths, count, dirs, MAX_FOLDERS);
	bool any = false;
	pthread_mutex_lock(&lock);
	load_locked();
	for (int d = 0; d < n; d++) {
		int i = find_locked(key_of(dirs[d]));
		if (i < 0) {
			continue;
		}
		char cover[1100], old[1100];
		snprintf(cover, sizeof(cover), "%s/%s", dirs[d], COVER_NAME);
		snprintf(old, sizeof(old), "%s/%s", dirs[d], OLD_COVER_NAME);
		if (exists(old)) {
			rename(old, cover); // the folder's own cover back in its place
		} else {
			unlink(cover); // there was none: the one saved here goes
		}
		free(choices[i].key);
		choices[i] = choices[--choice_count];
		any = true;
	}
	if (any) {
		write_locked();
	}
	pthread_mutex_unlock(&lock);
	free(dirs);
	return any;
}
