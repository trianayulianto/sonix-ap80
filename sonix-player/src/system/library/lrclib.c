#define _GNU_SOURCE
#include "lrclib.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <pthread.h>

#include "src/system/core/json.h"
#include "src/system/net/http.h"
#include "src/system/streaming/ytm.h"

#ifndef LRCLIB_API
#define LRCLIB_API "https://lrclib.net/api"
#endif
#ifndef NETEASE_API
#define NETEASE_API "https://music.163.com/api"
#endif
// Fewer letters than this in a record is a test upload, not lyrics.
#define LRCLIB_MIN_LETTERS 12
// NetEase: songs looked at from its search, and how many of them have their
// words fetched (one request each).
#define NETEASE_SEARCH_LIMIT 10
#define NETEASE_FETCH_MAX 3
#define NETEASE_TIMEOUT_SECS 15
// YouTube Music: songs from its search whose Lyrics tab is read.
#define YTM_LYRICS_MAX 2
// Songs whose Lyrics tab is asked for at most, found or not.
#define YTM_LYRICS_TRIES 4
#define YTM_SEARCH_MAX 10
// A search can keep the connection quiet for well over ten seconds while
// LRCLIB looks, and the TLS handshake on this CPU takes a few more.
#define LRCLIB_TIMEOUT_SECS 25
// LRCLIB drops a share of requests under load -- no answer, a 5xx or a 429 --
// and the same request a moment later goes through. Tries in all, with a
// growing pause between them.
#define LRCLIB_ATTEMPTS 3
#define LRCLIB_RETRY_PAUSE_SECS 2
// The free-text search after a search by tags that found nothing: one try,
// and shorter. It is the slow one of the two on LRCLIB's side, and the tags
// have already had their answer.
#define LRCLIB_FREE_ATTEMPTS 1
#define LRCLIB_FREE_TIMEOUT_SECS 15
// A search answers with up to twenty records, each with both kinds of lyrics.
#define LRCLIB_MAX_BYTES (1024 * 1024)
// What /api/get itself allows between the length asked for and the record's.
#define LRCLIB_DURATION_SLACK 2

// The query string of a search by tags; false when it does not fit.
static bool build_query(char *out, size_t size, const char *title, const char *artist) {
	char t[768], a[768];
	http_url_encode(title, t, sizeof(t));
	http_url_encode(artist, a, sizeof(a));
	int n = snprintf(out, size, "track_name=%s&artist_name=%s", t, a);
	return n > 0 && (size_t)n < size;
}

// The same two as free text, for a record filed with the tags spelled another
// way.
static bool build_free_query(char *out, size_t size, const char *title, const char *artist) {
	char words[600], q[1800];
	snprintf(words, sizeof(words), "%s %s", title, artist);
	http_url_encode(words, q, sizeof(q));
	int n = snprintf(out, size, "q=%s", q);
	return n > 0 && (size_t)n < size;
}

// A string field of a record, copied out whole; NULL when it is missing, null
// or empty.
static char *record_text(const json_doc_t *doc, int record, const char *key) {
	int tok = json_get(doc, record, key);
	if (tok < 0 || doc->toks[tok].type != JSON_STRING) {
		return NULL;
	}
	size_t size = (size_t)(doc->toks[tok].end - doc->toks[tok].start) + 1;
	char *text = malloc(size);
	if (!text) {
		return NULL;
	}
	if (!json_str(doc, tok, text, size) || !text[0]) {
		free(text);
		return NULL;
	}
	return text;
}

// GET with the retries above. A 404 or another 4xx is an answer and is not
// asked again.
static bool api_get(const char *url, int attempts, int timeout_secs, char **body, int *status) {
	for (int attempt = 1; attempt <= attempts; attempt++) {
		*status = 0;
		if (http_get_ex(url, NULL, false, body, NULL, LRCLIB_MAX_BYTES, timeout_secs, status)) {
			return true;
		}
		bool transient = *status <= 0 || *status == 429 || *status >= 500;
		const char *why = http_last_error();
		fprintf(stderr, "lrclib: attempt %d/%d failed (HTTP %d%s%s)\n", attempt, attempts, *status, why ? ": " : "", why ? why : "");
		if (!transient || attempt == attempts) {
			break;
		}
		sleep((unsigned)(LRCLIB_RETRY_PAUSE_SECS * attempt));
	}
	return false;
}

// Whether a record's words are words at all. LRCLIB takes submissions from
// anyone and a fuzzy search turns up the odd test upload ("kmn", "...") for a
// song it does not really have; those are no lyrics and are left out. The
// [mm:ss.xx] time tags of synced lines do not count, only what is sung.
static bool words_real(const char *text) {
	int letters = 0;
	bool in_tag = false;
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (*p == '[') {
			in_tag = true;
		} else if (*p == ']') {
			in_tag = false;
		} else if (!in_tag && (isalnum(*p) || *p >= 0x80)) {
			letters++;
		}
	}
	return letters >= LRCLIB_MIN_LETTERS;
}

// One search. Appends the records with words to *list; *instrumental notes one
// that says the track has none.
static lrclib_result_t search(const char *query, int attempts, int timeout_secs, lrclib_record_t **list, int *count, bool *instrumental) {
	char url[3200];
	int n = snprintf(url, sizeof(url), LRCLIB_API "/search?%s", query);
	if (n < 0 || (size_t)n >= sizeof(url)) {
		return LRCLIB_NOT_FOUND;
	}

	char *body = NULL;
	int status = 0;
	if (!api_get(url, attempts, timeout_secs, &body, &status)) {
		return status == 404 ? LRCLIB_NOT_FOUND : LRCLIB_NETWORK;
	}

	lrclib_result_t result = LRCLIB_NETWORK;
	json_doc_t doc;
	if (json_parse(body, &doc)) {
		int root = json_root(&doc);
		if (root >= 0 && doc.toks[root].type == JSON_ARRAY) {
			result = LRCLIB_NOT_FOUND;
			int total = json_len(&doc, root);
			lrclib_record_t *grown = total > 0 ? realloc(*list, sizeof(**list) * (size_t)(*count + total)) : NULL;
			if (grown) {
				*list = grown;
			}
			for (int i = 0; grown && i < total; i++) {
				int record = json_at(&doc, root, i);
				if (record < 0 || doc.toks[record].type != JSON_OBJECT) {
					continue;
				}
				lrclib_record_t *r = &(*list)[*count];
				memset(r, 0, sizeof(*r));
				r->text = record_text(&doc, record, "syncedLyrics");
				r->synced = r->text != NULL;
				if (!r->text) {
					r->text = record_text(&doc, record, "plainLyrics");
				}
				if (!r->text) {
					*instrumental |= json_obj_bool(&doc, record, "instrumental", false);
					continue;
				}
				if (!words_real(r->text)) {
					free(r->text);
					r->text = NULL;
					continue;
				}
				snprintf(r->source, sizeof(r->source), "LRCLIB");
				json_obj_str(&doc, record, "trackName", r->track, sizeof(r->track));
				json_obj_str(&doc, record, "artistName", r->artist, sizeof(r->artist));
				json_obj_str(&doc, record, "albumName", r->album, sizeof(r->album));
				r->duration = (int)(json_double(&doc, json_get(&doc, record, "duration"), 0.0) + 0.5);
				(*count)++;
			}
		}
		json_free(&doc);
	}
	free(body);
	return result;
}

// How likely a record is to be the track's: within the slack of its length
// above all, then timed, then from the same album, then the closer length.
static int rank_of(const lrclib_record_t *r, int duration, const char *album) {
	int score = 0;
	if (duration > 0 && r->duration > 0) {
		int off = abs(r->duration - duration);
		if (off <= LRCLIB_DURATION_SLACK) {
			score += 1000;
		}
		score += off < 99 ? 99 - off : 0;
	}
	if (r->synced) {
		score += 200;
	}
	if (album && album[0] && strcasecmp(r->album, album) == 0) {
		score += 100;
	}
	return score;
}

// Best first. An insertion sort, which keeps LRCLIB's own order between equals;
// there are never more than a few dozen.
static void rank(lrclib_record_t *list, int count, int duration, const char *album) {
	for (int i = 1; i < count; i++) {
		lrclib_record_t moving = list[i];
		int score = rank_of(&moving, duration, album);
		int j = i;
		while (j > 0 && rank_of(&list[j - 1], duration, album) < score) {
			list[j] = list[j - 1];
			j--;
		}
		list[j] = moving;
	}
}

// LRCLIB on its own: by the tags, then as free text.
static lrclib_result_t lrclib_only(const char *title, const char *artist, lrclib_record_t **list, int *found) {
	char query[2400];
	if (!artist || !artist[0]) {
		// Free text alone: the tag search needs both.
		if (!build_free_query(query, sizeof(query), title, "")) {
			return LRCLIB_NO_TAGS;
		}
		bool instrumental = false;
		lrclib_result_t r = search(query, LRCLIB_ATTEMPTS, LRCLIB_TIMEOUT_SECS, list, found, &instrumental);
		return r == LRCLIB_NOT_FOUND && *found == 0 && instrumental ? LRCLIB_INSTRUMENTAL : r;
	}
	if (!build_query(query, sizeof(query), title, artist)) {
		return LRCLIB_NO_TAGS;
	}
	bool instrumental = false;
	lrclib_result_t result = search(query, LRCLIB_ATTEMPTS, LRCLIB_TIMEOUT_SECS, list, found, &instrumental);
	if (result == LRCLIB_NOT_FOUND && *found == 0 && build_free_query(query, sizeof(query), title, artist)) {
		// LRCLIB has already said it has nothing under these tags: a free-text
		// search that does not answer leaves that as the answer, rather than
		// reporting LRCLIB as unreachable. What it does find is in `found`.
		search(query, LRCLIB_FREE_ATTEMPTS, LRCLIB_FREE_TIMEOUT_SECS, list, found, &instrumental);
	}
	if (*found == 0 && result == LRCLIB_NOT_FOUND && instrumental) {
		result = LRCLIB_INSTRUMENTAL;
	}
	return result;
}

// Appends one record, taking `text`. False (and `text` freed) when the list
// would not grow.
static bool append(lrclib_record_t **list, int *count, const lrclib_record_t *r, char *text) {
	lrclib_record_t *grown = realloc(*list, sizeof(**list) * (size_t)(*count + 1));
	if (!grown) {
		free(text);
		return false;
	}
	*list = grown;
	grown[*count] = *r;
	grown[*count].text = text;
	(*count)++;
	return true;
}

// Loose match of two names: one contains the other, ignoring case. Enough to
// keep a search's covers and karaoke versions by other artists out.
static bool names_meet(const char *a, const char *b) {
	if (!a[0] || !b[0]) {
		return true;
	}
	return strcasestr(a, b) || strcasestr(b, a);
}

// NetEase's own timed words, tidied: the credit lines it puts before the song
// ("[00:00.00] 作词 : ...") and the JSON lines of its newer format are left
// out. NULL when nothing sung is left, or the song is marked as having none.
static char *netease_tidy(const char *lrc) {
	if (strstr(lrc, "纯音乐")) { // "pure music": an instrumental
		return NULL;
	}
	char *out = malloc(strlen(lrc) + 1);
	if (!out) {
		return NULL;
	}
	char *w = out;
	const char *line = lrc;
	while (*line) {
		const char *end = strchr(line, '\n');
		size_t len = end ? (size_t)(end - line) : strlen(line);
		const char *body = line;
		while (body < line + len && *body == '[') {
			const char *close = memchr(body, ']', (size_t)(line + len - body));
			if (!close) {
				break;
			}
			body = close + 1;
		}
		size_t body_len = (size_t)(line + len - body);
		bool credit = false;
		const char *colon = memchr(body, ':', body_len);
		if (colon && colon - body < 24) {
			for (const unsigned char *c = (const unsigned char *)body; c < (const unsigned char *)colon; c++) {
				if (*c >= 0x80) {
					credit = true; // a Chinese role name before the colon
					break;
				}
			}
		}
		if (line[0] != '{' && !credit) {
			memcpy(w, line, len);
			w += len;
			*w++ = '\n';
		}
		if (!end) {
			break;
		}
		line = end + 1;
	}
	*w = '\0';
	if (!words_real(out)) {
		free(out);
		return NULL;
	}
	return out;
}

static const char NETEASE_HEADERS[] = "Referer: https://music.163.com/\r\n"
									  "User-Agent: Mozilla/5.0 (X11; Linux x86_64) Sonix\r\n";

// The words of one NetEase song, timed when it has times. NULL when none.
static char *netease_words(long long id, bool *synced) {
	char url[256];
	snprintf(url, sizeof(url), NETEASE_API "/song/lyric?id=%lld&lv=1&tv=-1", id);
	char *body = NULL;
	int status = 0;
	if (!http_get_ex(url, NETEASE_HEADERS, false, &body, NULL, LRCLIB_MAX_BYTES, NETEASE_TIMEOUT_SECS, &status)) {
		return NULL;
	}
	char *words = NULL;
	json_doc_t doc;
	if (json_parse(body, &doc)) {
		int root = json_root(&doc);
		if (!json_obj_bool(&doc, root, "nolyric", false)) {
			int lrc_obj = json_get(&doc, root, "lrc");
			char *lrc = lrc_obj >= 0 ? record_text(&doc, lrc_obj, "lyric") : NULL;
			if (lrc) {
				words = netease_tidy(lrc);
				free(lrc);
			}
		}
		json_free(&doc);
	}
	free(body);
	if (words) {
		*synced = strchr(words, '[') != NULL;
	}
	return words;
}

static bool netease_search(const char *title, const char *artist, lrclib_record_t **list, int *found) {
	char words[600], q[1800], form[2000];
	snprintf(words, sizeof(words), "%s %s", title, artist ? artist : "");
	http_url_encode(words, q, sizeof(q));
	snprintf(form, sizeof(form), "s=%s&type=1&limit=%d&offset=0", q, NETEASE_SEARCH_LIMIT);

	http_req_t req = {0};
	req.method = "POST";
	req.body = form;
	req.content_type = "application/x-www-form-urlencoded";
	req.extra_headers = NETEASE_HEADERS;
	char *body = NULL;
	size_t len = 0;
	int status = 0;
	if (!http_request(NETEASE_API "/search/get", &req, &body, &len, LRCLIB_MAX_BYTES, NETEASE_TIMEOUT_SECS, &status) ||
		status >= 400) {
		free(body);
		fprintf(stderr, "netease: search failed (HTTP %d)\n", status);
		return false;
	}

	typedef struct {
		long long id;
		lrclib_record_t r;
	} hit_t;
	hit_t hits[NETEASE_FETCH_MAX];
	int hit_n = 0;
	json_doc_t doc;
	bool answered = false;
	if (json_parse(body, &doc)) {
		answered = true;
		int songs = json_get(&doc, json_get(&doc, json_root(&doc), "result"), "songs");
		int n = json_len(&doc, songs);
		for (int i = 0; i < n && hit_n < NETEASE_FETCH_MAX; i++) {
			int song = json_at(&doc, songs, i);
			hit_t *h = &hits[hit_n];
			memset(h, 0, sizeof(*h));
			h->id = (long long)json_double(&doc, json_get(&doc, song, "id"), 0.0);
			json_obj_str(&doc, song, "name", h->r.track, sizeof(h->r.track));
			int artists = json_get(&doc, song, "artists");
			for (int a = 0; a < json_len(&doc, artists); a++) {
				char name[160];
				if (json_obj_str(&doc, json_at(&doc, artists, a), "name", name, sizeof(name))) {
					size_t used = strlen(h->r.artist);
					snprintf(h->r.artist + used, sizeof(h->r.artist) - used, "%s%s", used ? ", " : "", name);
				}
			}
			json_obj_str(&doc, json_get(&doc, song, "album"), "name", h->r.album, sizeof(h->r.album));
			h->r.duration = (int)(json_double(&doc, json_get(&doc, song, "duration"), 0.0) / 1000.0 + 0.5);
			if (h->id > 0 && names_meet(h->r.track, title) && (!artist || names_meet(h->r.artist, artist))) {
				hit_n++;
			}
		}
		json_free(&doc);
	}
	free(body);

	for (int i = 0; i < hit_n; i++) {
		bool synced = false;
		char *text = netease_words(hits[i].id, &synced);
		if (!text) {
			continue;
		}
		hits[i].r.synced = synced;
		snprintf(hits[i].r.source, sizeof(hits[i].r.source), "NetEase");
		append(list, found, &hits[i].r, text);
	}
	return answered;
}

static bool ytm_lyrics_search(const char *title, const char *artist, lrclib_record_t **list, int *found) {
	char query[600];
	snprintf(query, sizeof(query), "%s %s", title, artist ? artist : "");
	ytm_track_t *tracks = calloc(YTM_SEARCH_MAX, sizeof(*tracks));
	if (!tracks) {
		return false;
	}
	int n = ytm_search_tracks(query, 0, tracks, YTM_SEARCH_MAX);
	fprintf(stderr, "lyrics: YouTube Music search: %d songs\n", n);
	if (n < 0) {
		free(tracks);
		return false;
	}
	// Songs first: a music video found by the unfiltered search names no
	// artist and seldom has a Lyrics tab, so it is only tried after them.
	int fetched = 0, added = 0;
	for (int pass = 0; pass < 2; pass++)
	for (int i = 0; i < n && fetched < YTM_LYRICS_TRIES && added < YTM_LYRICS_MAX; i++) {
		const ytm_track_t *t = &tracks[i];
		if ((pass == 0) != (t->artist[0] != '\0')) {
			continue;
		}
		if (!names_meet(t->title, title) || (artist && t->artist[0] && !names_meet(t->artist, artist))) {
			continue;
		}
		char video_id[64];
		if (!ytm_key_for(t->id, video_id, sizeof(video_id))) {
			continue;
		}
		fetched++;
		char *text = ytm_lyrics(video_id, NULL, 0);
		fprintf(stderr, "lyrics: YouTube Music '%s' by '%s': %s\n", t->title, t->artist, text ? "words" : "none");
		if (!text || !words_real(text)) {
			free(text);
			continue;
		}
		lrclib_record_t r = {0};
		snprintf(r.track, sizeof(r.track), "%s", t->title);
		snprintf(r.artist, sizeof(r.artist), "%s", t->artist[0] ? t->artist : (artist ? artist : ""));
		snprintf(r.album, sizeof(r.album), "%s", t->album);
		r.duration = t->duration;
		snprintf(r.source, sizeof(r.source), "YouTube Music");
		if (append(list, found, &r, text)) {
			added++;
		}
	}
	free(tracks);
	return true;
}

// One source on a thread of its own: the three are asked at the same time, so
// the wait is that of the slowest rather than of all three.
typedef struct {
	const char *title;
	const char *artist;
	int which; // 0 LRCLIB, 1 NetEase, 2 YouTube Music
	lrclib_record_t *list;
	int found;
	lrclib_result_t result; // LRCLIB_NETWORK when the source did not answer
} source_job_t;

static void *source_worker(void *arg) {
	source_job_t *job = arg;
	switch (job->which) {
	case 0:
		job->result = lrclib_only(job->title, job->artist, &job->list, &job->found);
		break;
	case 1:
		job->result = netease_search(job->title, job->artist, &job->list, &job->found) ? LRCLIB_NOT_FOUND : LRCLIB_NETWORK;
		break;
	default:
		job->result = ytm_lyrics_search(job->title, job->artist, &job->list, &job->found) ? LRCLIB_NOT_FOUND : LRCLIB_NETWORK;
		break;
	}
	fprintf(stderr, "lyrics: source %d: %d records (%d)\n", job->which, job->found, (int)job->result);
	return NULL;
}

#define SOURCE_COUNT 3
#define PER_SOURCE_MAX 5

lrclib_result_t lrclib_search(const char *title, const char *artist, const char *album, int duration_secs, lrclib_record_t **records, int *count) {
	*records = NULL;
	*count = 0;
	if (!title || !title[0]) {
		return LRCLIB_NO_TAGS;
	}
	if (artist && !artist[0]) {
		artist = NULL;
	}

	source_job_t jobs[SOURCE_COUNT];
	pthread_t threads[SOURCE_COUNT];
	bool started[SOURCE_COUNT];
	for (int i = 0; i < SOURCE_COUNT; i++) {
		jobs[i] = (source_job_t){.title = title, .artist = artist, .which = i, .result = LRCLIB_NETWORK};
		started[i] = pthread_create(&threads[i], NULL, source_worker, &jobs[i]) == 0;
		if (!started[i]) {
			source_worker(&jobs[i]);
		}
	}

	lrclib_record_t *list = NULL;
	int found = 0;
	bool answered = false, instrumental = false;
	for (int i = 0; i < SOURCE_COUNT; i++) {
		if (started[i]) {
			pthread_join(threads[i], NULL);
		}
		answered |= jobs[i].result != LRCLIB_NETWORK;
		instrumental |= jobs[i].result == LRCLIB_INSTRUMENTAL;
		for (int k = 0; k < jobs[i].found; k++) {
			append(&list, &found, &jobs[i].list[k], jobs[i].list[k].text);
		}
		free(jobs[i].list);
	}

	if (found == 0) {
		free(list);
		lrclib_result_t result = !answered ? LRCLIB_NETWORK : instrumental ? LRCLIB_INSTRUMENTAL : LRCLIB_NOT_FOUND;
		fprintf(stderr, "lyrics: '%s' by '%s': %d\n", title, artist ? artist : "", (int)result);
		return result;
	}

	rank(list, found, duration_secs > 0 && duration_secs <= 3600 ? duration_secs : 0, album);

	// LRCLIB alone can answer with twenty uploads of one song; the best few of
	// each source keep the others in sight.
	int kept = 0;
	for (int i = 0; i < found; i++) {
		int same = 0;
		for (int k = 0; k < kept; k++) {
			same += strcmp(list[k].source, list[i].source) == 0;
		}
		if (same < PER_SOURCE_MAX) {
			list[kept++] = list[i];
		} else {
			free(list[i].text);
		}
	}
	found = kept;
	fprintf(stderr, "lyrics: '%s' by '%s': %d records\n", title, artist ? artist : "", found);
	*records = list;
	*count = found;
	return LRCLIB_OK;
}

void lrclib_free(lrclib_record_t *records, int count) {
	if (!records) {
		return;
	}
	for (int i = 0; i < count; i++) {
		free(records[i].text);
	}
	free(records);
}

// "<dir>/<file name without its extension>.lrc".
static bool lrc_path_for(const char *path, char *out, size_t size) {
	const char *slash = strrchr(path, '/');
	const char *base = slash ? slash + 1 : path;
	const char *dot = strrchr(base, '.');
	size_t stem = dot && dot != base ? (size_t)(dot - path) : strlen(path);
	int n = snprintf(out, size, "%.*s.lrc", (int)stem, path);
	return n > 0 && (size_t)n < size;
}

// Written to a temporary name and renamed, so a card pulled halfway leaves no
// half file for lyrics_load() to find.
bool lrclib_save(const char *path, const char *text) {
	char target[1100], temp[1110];
	if (!path || !text || !lrc_path_for(path, target, sizeof(target))) {
		return false;
	}
	snprintf(temp, sizeof(temp), "%s.part", target);
	FILE *f = fopen(temp, "wb");
	if (!f) {
		return false;
	}
	size_t len = strlen(text);
	bool ok = fwrite(text, 1, len, f) == len;
	if (ok && len > 0 && text[len - 1] != '\n') {
		ok = fputc('\n', f) != EOF;
	}
	ok = fflush(f) == 0 && ok;
	ok = fsync(fileno(f)) == 0 && ok;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(temp, target) != 0) {
		unlink(temp);
		fprintf(stderr, "lrclib: could not write %s\n", target);
		return false;
	}
	fprintf(stderr, "lrclib: saved %s (%zu bytes)\n", target, len);
	return true;
}
