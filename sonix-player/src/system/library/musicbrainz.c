#include "musicbrainz.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "src/system/core/json.h"
#include "src/system/device/sonixpkg.h"
#include "src/system/net/http.h"

#ifndef MUSICBRAINZ_API
#define MUSICBRAINZ_API "https://musicbrainz.org/ws/2"
#endif
#define MB_AGENT "User-Agent: Sonix/" SONIXPKG_VERSION " ( https://github.com/Fos4ity/sonix-ap80 )\r\n" \
				 "Accept: application/json\r\n"
#ifndef COVERART_API
#define COVERART_API "https://coverartarchive.org"
#endif
#define CA_AGENT "User-Agent: Sonix/" SONIXPKG_VERSION " ( https://github.com/Fos4ity/sonix-ap80 )\r\n"
#define CA_MAX_BYTES (4 * 1024 * 1024)
#define MB_TIMEOUT_SECS 20
#define MB_ATTEMPTS 3
// A release of a box set runs to a few hundred kilobytes.
#define MB_MAX_BYTES (3 * 1024 * 1024)
#define MB_SEARCH_LIMIT 15
// MusicBrainz allows one request a second from a client; a little more is
// left between two, since a 503 for going faster costs a whole retry.
#define MB_GAP_MS 1100

static pthread_mutex_t pace_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t last_request_ms;

static uint64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

// Waits until a request may go out, and books the slot.
static void pace(void) {
	pthread_mutex_lock(&pace_lock);
	uint64_t now = now_ms();
	if (last_request_ms && now < last_request_ms + MB_GAP_MS) {
		usleep((useconds_t)((last_request_ms + MB_GAP_MS - now) * 1000u));
	}
	last_request_ms = now_ms();
	pthread_mutex_unlock(&pace_lock);
}

// GET with retries. A 503 is MusicBrainz asking to slow down; it and no answer
// at all are tried again after a pause, anything else is the answer.
static bool api_get(const char *url, char **body, int *status) {
	for (int attempt = 1; attempt <= MB_ATTEMPTS; attempt++) {
		pace();
		*status = 0;
		if (http_get_ex(url, MB_AGENT, false, body, NULL, MB_MAX_BYTES, MB_TIMEOUT_SECS, status)) {
			return true;
		}
		bool transient = *status <= 0 || *status == 429 || *status >= 500;
		const char *why = http_last_error();
		fprintf(stderr, "musicbrainz: attempt %d/%d failed (HTTP %d%s%s)\n", attempt, MB_ATTEMPTS, *status,
				why ? ": " : "", why ? why : "");
		if (!transient || attempt == MB_ATTEMPTS) {
			break;
		}
		sleep((unsigned)attempt);
	}
	return false;
}

// `text` as a Lucene phrase: inside the quotes only '"' and '\' need a
// backslash.
static void phrase(const char *text, char *out, size_t size) {
	size_t w = 0;
	for (const char *p = text; *p && w + 2 < size; p++) {
		if (*p == '"' || *p == '\\') {
			out[w++] = '\\';
		}
		out[w++] = *p;
	}
	out[w] = '\0';
}

// `text` as plain words: every character Lucene would read as syntax becomes
// a space.
static void words(const char *text, char *out, size_t size) {
	size_t w = 0;
	for (const char *p = text; *p && w + 1 < size; p++) {
		out[w++] = strchr("+-&|!(){}[]^\"~*?:\\/", *p) ? ' ' : *p;
	}
	out[w] = '\0';
}

// An artist-credit array as one line: each name followed by its join phrase
// ("Simon", " & ", "Garfunkel").
static void credit_line(const json_doc_t *doc, int credit, char *out, size_t size) {
	out[0] = '\0';
	if (credit < 0 || doc->toks[credit].type != JSON_ARRAY) {
		return;
	}
	size_t used = 0;
	int n = json_len(doc, credit);
	for (int i = 0; i < n && used + 1 < size; i++) {
		int part = json_at(doc, credit, i);
		char name[256] = "", join[64] = "";
		json_obj_str(doc, part, "name", name, sizeof(name));
		json_obj_str(doc, part, "joinphrase", join, sizeof(join));
		int wrote = snprintf(out + used, size - used, "%s%s", name, join);
		if (wrote < 0) {
			break;
		}
		used += (size_t)wrote;
		if (used >= size) {
			used = size - 1;
			out[used] = '\0';
		}
	}
}

// The release fields a search result and a lookup share.
static void read_release(const json_doc_t *doc, int rel, mb_release_t *r) {
	memset(r, 0, sizeof(*r));
	json_obj_str(doc, rel, "id", r->id, sizeof(r->id));
	json_obj_str(doc, rel, "title", r->title, sizeof(r->title));
	credit_line(doc, json_get(doc, rel, "artist-credit"), r->artist, sizeof(r->artist));
	char date[16] = "";
	json_obj_str(doc, rel, "date", date, sizeof(date));
	r->year = atoi(date);
	json_obj_str(doc, rel, "country", r->country, sizeof(r->country));
	r->score = (int)json_obj_long(doc, rel, "score", 0);
	r->tracks = (int)json_obj_long(doc, rel, "track-count", 0);
	int media = json_get(doc, rel, "media");
	if (media >= 0 && doc->toks[media].type == JSON_ARRAY) {
		r->discs = json_len(doc, media);
		int first = json_at(doc, media, 0);
		if (first >= 0) {
			json_obj_str(doc, first, "format", r->format, sizeof(r->format));
		}
		if (r->tracks == 0) {
			for (int i = 0; i < r->discs; i++) {
				r->tracks += (int)json_obj_long(doc, json_at(doc, media, i), "track-count", 0);
			}
		}
	}
}

static int rank_of(const mb_release_t *r, int local_tracks, bool official) {
	int score = r->score;
	if (local_tracks > 0 && r->tracks == local_tracks) {
		score += 30;
	}
	if (official) {
		score += 10;
	}
	return score;
}

static mb_result_t search(const char *query, int local_tracks, mb_release_t **list, int *count) {
	char encoded[1600], url[2000];
	http_url_encode(query, encoded, sizeof(encoded));
	int n = snprintf(url, sizeof(url), MUSICBRAINZ_API "/release/?query=%s&limit=%d&fmt=json", encoded,
					 MB_SEARCH_LIMIT);
	if (n < 0 || (size_t)n >= sizeof(url)) {
		return MB_NO_TAGS;
	}
	char *body = NULL;
	int status = 0;
	if (!api_get(url, &body, &status)) {
		return status == 404 ? MB_NOT_FOUND : MB_NETWORK;
	}
	mb_result_t result = MB_NETWORK;
	json_doc_t doc;
	if (json_parse(body, &doc)) {
		int releases = json_get(&doc, json_root(&doc), "releases");
		if (releases >= 0 && doc.toks[releases].type == JSON_ARRAY) {
			result = MB_NOT_FOUND;
			int total = json_len(&doc, releases);
			mb_release_t *grown = total > 0 ? realloc(*list, sizeof(**list) * (size_t)(*count + total)) : NULL;
			if (grown) {
				*list = grown;
			}
			for (int i = 0; grown && i < total; i++) {
				int rel = json_at(&doc, releases, i);
				mb_release_t r;
				read_release(&doc, rel, &r);
				if (!r.id[0]) {
					continue;
				}
				// The same release found by both searches is listed once.
				bool seen = false;
				for (int j = 0; j < *count && !seen; j++) {
					seen = strcmp((*list)[j].id, r.id) == 0;
				}
				if (seen) {
					continue;
				}
				char state[32] = "";
				json_obj_str(&doc, rel, "status", state, sizeof(state));
				r.score = rank_of(&r, local_tracks, strcasecmp(state, "Official") == 0);
				(*list)[(*count)++] = r;
				result = MB_OK;
			}
		}
		json_free(&doc);
	}
	free(body);
	return result;
}

// Best first, MusicBrainz's order kept between equals.
static void rank(mb_release_t *list, int count) {
	for (int i = 1; i < count; i++) {
		mb_release_t moving = list[i];
		int j = i;
		while (j > 0 && list[j - 1].score < moving.score) {
			list[j] = list[j - 1];
			j--;
		}
		list[j] = moving;
	}
}

mb_result_t musicbrainz_search(const char *album, const char *artist, int local_tracks, mb_release_t **releases,
							   int *count) {
	*releases = NULL;
	*count = 0;
	if (!album || !album[0]) {
		return MB_NO_TAGS;
	}
	char a[600], b[600], query[1400];
	phrase(album, a, sizeof(a));
	if (artist && artist[0]) {
		phrase(artist, b, sizeof(b));
		snprintf(query, sizeof(query), "release:\"%s\" AND artist:\"%s\"", a, b);
	} else {
		snprintf(query, sizeof(query), "release:\"%s\"", a);
	}
	mb_result_t result = search(query, local_tracks, releases, count);

	// Names spelled another way than MusicBrainz has them: the same words, not
	// as phrases.
	if (*count == 0 && result != MB_NETWORK) {
		words(album, a, sizeof(a));
		words(artist ? artist : "", b, sizeof(b));
		snprintf(query, sizeof(query), "%s %s", a, b);
		mb_result_t loose = search(query, local_tracks, releases, count);
		if (*count > 0) {
			result = loose;
		}
	}

	if (*count == 0) {
		free(*releases);
		*releases = NULL;
		fprintf(stderr, "musicbrainz: '%s' by '%s': %d\n", album, artist ? artist : "", (int)result);
		return result;
	}
	rank(*releases, *count);
	fprintf(stderr, "musicbrainz: '%s' by '%s': %d releases\n", album, artist ? artist : "", *count);
	return MB_OK;
}

mb_result_t musicbrainz_release(const char *id, mb_release_full_t *out) {
	memset(out, 0, sizeof(*out));
	if (!id || !id[0] || strlen(id) > 36 || strspn(id, "0123456789abcdef-") != strlen(id)) {
		return MB_NO_TAGS;
	}
	char url[256];
	snprintf(url, sizeof(url), MUSICBRAINZ_API "/release/%s?inc=recordings+artist-credits&fmt=json", id);
	char *body = NULL;
	int status = 0;
	if (!api_get(url, &body, &status)) {
		return status == 404 ? MB_NOT_FOUND : MB_NETWORK;
	}
	mb_result_t result = MB_NETWORK;
	json_doc_t doc;
	if (json_parse(body, &doc)) {
		int root = json_root(&doc);
		read_release(&doc, root, &out->release);
		int media = json_get(&doc, root, "media");
		if (out->release.id[0] && media >= 0 && doc.toks[media].type == JSON_ARRAY) {
			int total = 0;
			for (int d = 0; d < json_len(&doc, media); d++) {
				int tracks = json_get(&doc, json_at(&doc, media, d), "tracks");
				total += tracks >= 0 ? json_len(&doc, tracks) : 0;
			}
			out->tracks = total > 0 ? calloc((size_t)total, sizeof(*out->tracks)) : NULL;
			for (int d = 0; out->tracks && d < json_len(&doc, media); d++) {
				int medium = json_at(&doc, media, d);
				int disc = (int)json_obj_long(&doc, medium, "position", d + 1);
				int tracks = json_get(&doc, medium, "tracks");
				for (int t = 0; tracks >= 0 && t < json_len(&doc, tracks); t++) {
					int track = json_at(&doc, tracks, t);
					mb_track_t *m = &out->tracks[out->track_count++];
					m->disc = disc > 0 ? disc : d + 1;
					m->position = (int)json_obj_long(&doc, track, "position", t + 1);
					json_obj_str(&doc, track, "title", m->title, sizeof(m->title));
					credit_line(&doc, json_get(&doc, track, "artist-credit"), m->artist, sizeof(m->artist));
					if (!m->artist[0]) {
						snprintf(m->artist, sizeof(m->artist), "%s", out->release.artist);
					}
					m->length_secs = (int)((json_obj_long(&doc, track, "length", 0) + 500) / 1000);
				}
			}
			out->release.discs = json_len(&doc, media);
			out->release.tracks = out->track_count;
			result = out->track_count > 0 ? MB_OK : MB_NOT_FOUND;
		}
		json_free(&doc);
	}
	free(body);
	if (result != MB_OK) {
		musicbrainz_release_free(out);
	}
	return result;
}

void musicbrainz_release_free(mb_release_full_t *release) {
	if (!release) {
		return;
	}
	free(release->tracks);
	memset(release, 0, sizeof(*release));
}

// The Cover Art Archive keeps the pictures of MusicBrainz releases; the front
// one comes in a few sizes, and the archive answers with a redirect to where
// the file is. No pacing: the one-a-second rule is MusicBrainz's own.
mb_result_t musicbrainz_cover(const char *id, int size, char **jpeg, size_t *len) {
	*jpeg = NULL;
	*len = 0;
	if (!id || !id[0]) {
		return MB_NO_TAGS;
	}
	int px = size >= 1200 ? 1200 : size >= 500 ? 500 : 250;
	char url[256];
	snprintf(url, sizeof(url), COVERART_API "/release/%s/front-%d", id, px);
	for (int attempt = 1; attempt <= 2; attempt++) {
		int status = 0;
		if (http_get_ex(url, CA_AGENT, false, jpeg, len, CA_MAX_BYTES, MB_TIMEOUT_SECS, &status)) {
			if (*len < 4) {
				free(*jpeg);
				*jpeg = NULL;
				*len = 0;
				return MB_NOT_FOUND;
			}
			return MB_OK;
		}
		if (status == 404) {
			return MB_NOT_FOUND; // the release has no front picture
		}
		if (status > 0 && status < 500) {
			break;
		}
		sleep((unsigned)attempt);
	}
	return MB_NETWORK;
}
