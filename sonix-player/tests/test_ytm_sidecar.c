/* The queue writes tags before the artwork download, even on a cache hit. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/net/http.h"
#include "src/system/streaming/streamcache_store.h"
#include "src/system/streaming/ytmcache.h"

static int requests, px = 320;
static const char *reply;

int ytm_cover_px(void) { return px; }
bool ytmcache_ready(void) { return true; }
bool ytmcache_find(long id, char *path, size_t size) {
	snprintf(path, size, "%ld.opus", id);
	return true;
}
void ytmcache_path(long id, const char *mime, char *path, size_t size) {
	(void)mime;
	ytmcache_find(id, path, size);
}

const char *http_last_error(void) { return "mock failure"; }
bool http_get(const char *url, char **body, size_t *len, size_t limit, int timeout) {
	assert(url && *url && limit && timeout);
	requests++;
	*body = reply ? strdup(reply) : NULL;
	*len = reply ? strlen(reply) : 0;
	return reply != NULL;
}

static void write_track(const char *url) {
	ytmcache_write_sidecars(7, "audio/opus", "Title", "Artist", "Album", "ID", 2, url);
}

static void check(int expected, const char *image, const char *size) {
	char buf[64];
	assert(requests == expected);
	FILE *f = fopen("7.jpg", "rb");
	assert(f && fgets(buf, sizeof(buf), f) && !strcmp(buf, image) && !fclose(f));
	assert(streamcache_store_read_tag("7.opus", "cover_px", buf, sizeof(buf)) && !strcmp(buf, size));
	assert(streamcache_store_read_tag("7.opus", "title", buf, sizeof(buf)) && !strcmp(buf, "Title"));
}

int main(void) {
	char folder[] = "/tmp/sonix-art-XXXXXX";
	assert(mkdtemp(folder) && !chdir(folder));
	FILE *f = fopen("7.opus.tags", "w");
	assert(f && fputs("cover_px=320\n", f) >= 0 && !fclose(f));
	f = fopen("7.jpg", "wb");
	assert(f && fputs("padded", f) >= 0 && !fclose(f));

	const char *art = "https://yt3.googleusercontent.com/album";
	write_track(NULL);
	reply = "square";
	write_track(art);
	check(1, "square", "320");
	write_track(NULL);
	write_track(art);
	check(1, "square", "320");

	px = 480;
	write_track(NULL);
	check(1, "square", "320");
	reply = NULL;
	write_track(art);
	check(2, "square", "320");
	reply = "large";
	write_track(art);
	check(3, "large", "480");
	art = "https://yt3.googleusercontent.com/replacement";
	reply = "";
	write_track(art);
	check(4, "large", "480");
	reply = "replacement";
	assert(!mkdir("7.jpg.tmp", 0700));
	write_track(art);
	check(5, "large", "480");
	assert(!rmdir("7.jpg.tmp"));
	write_track(art);
	check(6, "replacement", "480");
	assert(!unlink("7.jpg"));
	write_track(art);
	check(7, "replacement", "480");
	assert(!unlink("7.jpg") && !unlink("7.opus.tags") && !chdir("/") && !rmdir(folder));
	puts("ytm_sidecar: OK");
}
