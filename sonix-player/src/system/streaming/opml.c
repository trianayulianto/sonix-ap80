#include "opml.h"

#include "xmltext.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/streaming/podcastdl.h"

// An export from a phone app with a few hundred podcasts is well under a
// hundred kilobytes; anything far larger is not a subscription list.
#define OPML_MAX_BYTES (2 * 1024 * 1024)

// ---------------------------------------------------------------------------
// finding the files
// ---------------------------------------------------------------------------

static bool has_opml_extension(const char *name) {
	const char *dot = strrchr(name, '.');
	return dot && strcasecmp(dot, ".opml") == 0;
}

static int path_cmp(const void *a, const void *b) {
	const char *x = strrchr((const char *)a, '/');
	const char *y = strrchr((const char *)b, '/');
	return strcasecmp(x ? x + 1 : (const char *)a, y ? y + 1 : (const char *)b);
}

static int find_in(const char *dir_path, char (*out)[512], int count, int max) {
	DIR *dir = opendir(dir_path);
	if (!dir) {
		return count;
	}
	struct dirent *de;
	while (count < max && (de = readdir(dir)) != NULL) {
		// Dot files too: a Mac leaves a "._name.opml" beside every file it
		// copies, and that is not a list.
		if (de->d_name[0] == '.' || !has_opml_extension(de->d_name)) {
			continue;
		}
		char full[512];
		if (snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name) >= (int)sizeof(full)) {
			continue;
		}
		struct stat st;
		if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
			continue;
		}
		snprintf(out[count++], 512, "%s", full);
	}
	closedir(dir);
	return count;
}

int opml_find_files(const char *card_root, char (*out)[512], int max) {
	if (!card_root || !card_root[0] || !out || max <= 0) {
		return 0;
	}
	int count = find_in(card_root, out, 0, max);
	char folder[512];
	snprintf(folder, sizeof(folder), "%.480s/%s", card_root, PODCASTDL_FOLDER);
	count = find_in(folder, out, count, max);
	qsort(out, (size_t)count, sizeof(out[0]), path_cmp);
	return count;
}

// ---------------------------------------------------------------------------
// reading
// ---------------------------------------------------------------------------

int opml_read(const char *path, opml_feed_t *out, int max) {
	if (!path || !out || max <= 0) {
		return -1;
	}
	FILE *f = fopen(path, "rb");
	if (!f) {
		return -1;
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return -1;
	}
	long size = ftell(f);
	if (size <= 0 || size > OPML_MAX_BYTES) {
		fclose(f);
		return size == 0 ? 0 : -1;
	}
	rewind(f);
	char *text = malloc((size_t)size + 1);
	if (!text) {
		fclose(f);
		return -1;
	}
	size_t got = fread(text, 1, (size_t)size, f);
	fclose(f);
	text[got] = '\0';

	int count = 0;
	const char *p = text;
	const char *end = text + got;
	while (count < max && p < end) {
		const char *open = strchr(p, '<');
		if (!open) {
			break;
		}
		if (strncasecmp(open + 1, "outline", 7) != 0 ||
			!(isspace((unsigned char)open[8]) || open[8] == '/' || open[8] == '>')) {
			p = open + 1;
			continue;
		}
		// The tag's end: the first '>' outside quotes.
		const char *q = open + 8;
		char quote = 0;
		while (q < end && (quote || *q != '>')) {
			if (quote && *q == quote) {
				quote = 0;
			} else if (!quote && (*q == '"' || *q == '\'')) {
				quote = *q;
			}
			q++;
		}
		opml_feed_t feed;
		memset(&feed, 0, sizeof(feed));
		if (xml_attribute(open + 8, q, "xmlUrl", feed.url, sizeof(feed.url)) && feed.url[0]) {
			if (!xml_attribute(open + 8, q, "title", feed.title, sizeof(feed.title)) || !feed.title[0]) {
				xml_attribute(open + 8, q, "text", feed.title, sizeof(feed.title));
			}
			if (!feed.title[0]) {
				snprintf(feed.title, sizeof(feed.title), "%.*s", (int)sizeof(feed.title) - 1, feed.url);
			}
			bool seen = false;
			for (int i = 0; i < count && !seen; i++) {
				seen = strcmp(out[i].url, feed.url) == 0;
			}
			if (!seen) {
				out[count++] = feed;
			}
		}
		p = q < end ? q + 1 : end;
	}
	free(text);
	return count;
}

// ---------------------------------------------------------------------------
// writing
// ---------------------------------------------------------------------------

static void write_escaped(FILE *f, const char *text) {
	for (const char *c = text; *c; c++) {
		switch (*c) {
		case '&':
			fputs("&amp;", f);
			break;
		case '<':
			fputs("&lt;", f);
			break;
		case '>':
			fputs("&gt;", f);
			break;
		case '"':
			fputs("&quot;", f);
			break;
		default:
			fputc(*c, f);
			break;
		}
	}
}

bool opml_write(const char *path, const opml_feed_t *feeds, int count) {
	if (!path || !path[0] || (!feeds && count > 0)) {
		return false;
	}
	char tmp[560];
	snprintf(tmp, sizeof(tmp), "%.540s.tmp", path);
	FILE *f = fopen(tmp, "w");
	if (!f) {
		return false;
	}
	fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n", f);
	fputs("<opml version=\"2.0\">\n", f);
	fputs("  <head>\n    <title>Sonix Player</title>\n  </head>\n", f);
	fputs("  <body>\n", f);
	for (int i = 0; i < count; i++) {
		fputs("    <outline type=\"rss\" text=\"", f);
		write_escaped(f, feeds[i].title);
		fputs("\" title=\"", f);
		write_escaped(f, feeds[i].title);
		fputs("\" xmlUrl=\"", f);
		write_escaped(f, feeds[i].url);
		fputs("\"/>\n", f);
	}
	fputs("  </body>\n</opml>\n", f);
	bool ok = fflush(f) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0) {
		remove(tmp);
		return false;
	}
	sync();
	return true;
}
