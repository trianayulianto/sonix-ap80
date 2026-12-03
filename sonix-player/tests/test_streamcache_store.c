// Host test for the on-card half of the streaming caches. Uses a temporary
// directory: path shape, markers, measuring, pruning, protected/recent sweeps
// and the .tags reader.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "src/system/streaming/streamcache_store.h"

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                         \
			printf("test_streamcache_store: FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
			return 1;                                                                                      \
		}                                                                                                      \
	} while (0)

static void write_file(const char *path, const char *body) {
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fputs(body, f);
	fclose(f);
}

static void write_bytes(const char *path, int n) {
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	for (int i = 0; i < n; i++) {
		fputc('x', f);
	}
	fclose(f);
}

static void set_atime(const char *path, long secs) {
	struct timeval tv[2];
	tv[0].tv_sec = secs;
	tv[0].tv_usec = 0;
	tv[1].tv_sec = secs;
	tv[1].tv_usec = 0;
	utimes(path, tv);
}

int main(void) {
	char root[] = "/tmp/streamcache-test-XXXXXX";
	CHECK(mkdtemp(root) != NULL);

	streamcache_store_t store = STREAMCACHE_STORE_INIT("testcache", "test-art", 250, 1000);
	streamcache_store_set_root(&store, root, "cache");
	CHECK(streamcache_store_ready(&store));
	CHECK(streamcache_store_ensure_dir(&store));

	char path[512];
	streamcache_store_path(&store, "42", "flac", path, sizeof(path));
	char expect[544];
	snprintf(expect, sizeof(expect), "%s/cache/42.flac", root);
	CHECK(strcmp(path, expect) == 0);
	CHECK(streamcache_store_owns(&store, path));
	CHECK(!streamcache_store_owns(&store, "/elsewhere/42.flac"));

	char marker[544];
	streamcache_store_marker_path(path, marker, sizeof(marker));
	snprintf(expect, sizeof(expect), "%s.incompleto", path);
	CHECK(strcmp(marker, expect) == 0);

	write_bytes(path, 100);
	CHECK(streamcache_store_have_file(path, NULL, 0));
	write_file(marker, "");
	CHECK(!streamcache_store_have_file(path, NULL, 0)); // an empty marker means unfinished
	remove(marker);
	CHECK(streamcache_store_bytes(&store) == 100);

	// The .tags sidecar.
	char tags[544];
	snprintf(tags, sizeof(tags), "%s.tags", path);
	write_file(tags, "album_id=abc123\ncover_px=480\n");
	char value[64];
	CHECK(streamcache_store_read_tag(path, "album_id", value, sizeof(value)));
	CHECK(strcmp(value, "abc123") == 0);
	CHECK(!streamcache_store_read_tag(path, "missing", value, sizeof(value)));

	// Pruning drops the oldest until the ceiling fits.
	char p2[512], p3[512], p4[512];
	streamcache_store_path(&store, "43", "flac", p2, sizeof(p2));
	streamcache_store_path(&store, "44", "flac", p3, sizeof(p3));
	streamcache_store_path(&store, "45", "flac", p4, sizeof(p4));
	write_bytes(p2, 100);
	write_bytes(p3, 100);
	write_bytes(p4, 100);
	set_atime(path, 1000);
	set_atime(p2, 2000);
	set_atime(p3, 3000);
	set_atime(p4, 4000);
	CHECK(streamcache_store_bytes(&store) >= 400);
	streamcache_store_prune(&store, 0);
	CHECK(streamcache_store_bytes(&store) <= 250);

	// While the queue still needs 44, and 45 has just been played, a
	// keep-playing sweep spares both.
	streamcache_store_set_protected(&store, (const char *const[]){p3}, 1);
	streamcache_store_note_played(&store, p4);
	streamcache_store_clear(&store, true);
	struct stat st;
	CHECK(stat(p3, &st) == 0);
	CHECK(stat(p4, &st) == 0);
	streamcache_store_set_protected(&store, NULL, 0);

	// An explicit clear takes everything, and exit also clears the cover dir.
	char art[512];
	snprintf(art, sizeof(art), "%s/test-art", root);
	mkdir(art, 0777);
	char cover[600];
	snprintf(cover, sizeof(cover), "%s/44.jpg", art);
	write_file(cover, "jpg");
	streamcache_store_clear_on_exit(&store);
	CHECK(stat(p2, &st) != 0);
	CHECK(stat(p3, &st) != 0);
	CHECK(stat(p4, &st) != 0);
	CHECK(stat(cover, &st) != 0);

	// Clean up what the test created.
	remove(tags);
	char sub[512];
	snprintf(sub, sizeof(sub), "%s/cache", root);
	rmdir(sub);
	rmdir(art);
	rmdir(root);

	printf("test_streamcache_store: ok\n");
	return 0;
}
