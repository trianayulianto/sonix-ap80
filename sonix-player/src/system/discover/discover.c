#define _GNU_SOURCE 1
#include "discover.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "src/system/core/config.h"
#include "src/system/core/json.h"
#include "src/system/device/sonixpkg.h"
#include "src/system/library/library.h"
#include "src/system/library/listeningstats.h"
#include "src/system/net/http.h"
#include "src/system/net/wifi.h"

// Deezer's public catalogue: no key, no sign-in.
#ifndef DISCOVER_API
#define DISCOVER_API "https://api.deezer.com"
#endif
#define AGENT "User-Agent: Sonix/" SONIXPKG_VERSION " ( https://github.com/Fos4ity/sonix-ap80 )\r\n"
#define TIMEOUT_SECS 15
#define BODY_LIMIT (512 * 1024)

// The most played artists the neighbours are looked for, and how many
// neighbours of each are asked for.
#define SEEDS_MAX 8
#define SIMILAR_PER_SEED 25
// The card's artists, left out of the personal list.
#define KNOWN_MAX 1500
#define CANDIDATES_MAX (SEEDS_MAX * SIMILAR_PER_SEED)
// How long the personal list is served again before it is built anew.
#define CACHE_SECS (6 * 3600)
#define CACHE_VERSION "discover1"
// The artists shown lately, which a forced reload steps over.
#define RECENT_MAX 72

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static bool started;
static bool request_waiting;
static bool request_force;
static char request_seed[128];
static bool working;

static discover_rec_t recs[DISCOVER_MAX];
static int rec_count;
static discover_state_t state = DISCOVER_IDLE;
static char why_text[160];
static char current_seed[128];
static unsigned serial;
// Moves with each request: a build that has been asked again stops writing.
static unsigned generation;
static unsigned build_generation; // worker only

// The personal list as last built, for serving again. Worker only.
static discover_rec_t kept[DISCOVER_MAX];
static int kept_count;
static long long kept_when;
static bool kept_loaded;

// Worker only.
static char recent[RECENT_MAX][128];
static int recent_count;
static int recent_next;

static void bump_locked(void) { serial++; }

static bool stale(void) {
	pthread_mutex_lock(&lock);
	bool gone = generation != build_generation;
	pthread_mutex_unlock(&lock);
	return gone;
}

// ---------------------------------------------------------------------------
// requests
// ---------------------------------------------------------------------------

static void pause_ms(long ms) {
	struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
	nanosleep(&ts, NULL);
}

// One call: `fmt` and its arguments make the path and query after the host. On
// success the parsed document is in *doc and the body, which it points into,
// in *body; free both. On failure `why` says what went wrong, in the service's
// own words when it answered, and *reached tells whether it answered at all.
static bool api_get(json_doc_t *doc, char **body, char *why, size_t why_size, bool *reached, const char *fmt,
					...) __attribute__((format(printf, 6, 7)));

static bool api_get(json_doc_t *doc, char **body, char *why, size_t why_size, bool *reached, const char *fmt,
					...) {
	char url[1400];
	int used = snprintf(url, sizeof(url), "%s", DISCOVER_API);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(url + used, sizeof(url) - (size_t)used, fmt, ap);
	va_end(ap);

	*reached = false;
	for (int attempt = 0; attempt < 2; attempt++) {
		*body = NULL;
		int status = 0;
		if (!http_get_ex(url, AGENT, true, body, NULL, BODY_LIMIT, TIMEOUT_SECS, &status) || !*body) {
			const char *err = http_last_error();
			snprintf(why, why_size, "%s", err && err[0] ? err : "no answer");
			free(*body);
			*body = NULL;
			return false;
		}
		if (!json_parse(*body, doc)) {
			snprintf(why, why_size, "HTTP %d", status);
			free(*body);
			*body = NULL;
			return false;
		}
		*reached = true;
		int err = json_get(doc, json_root(doc), "error");
		if (err < 0) {
			return true;
		}
		long code = json_obj_long(doc, err, "code", 0);
		if (!json_obj_str(doc, err, "message", why, why_size) || !why[0]) {
			snprintf(why, why_size, "error %ld", code);
		}
		json_free(doc);
		free(*body);
		*body = NULL;
		// Code 4 is the quota, fifty calls in five seconds: worth one more try
		// after a breath. Anything else will not change by asking again.
		if (code != 4) {
			return false;
		}
		pause_ms(2500);
	}
	return false;
}

// A picture address that names a picture: the catalogue answers an artist or
// album without one with an address whose picture name is empty
// (".../images/cover//500x500..."), which serves a grey placeholder.
// Only https addresses without spaces or control characters are fetched: the
// address comes from the network and goes straight to the picture loader.
static bool real_picture(const char *url) {
	for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
		if (*p <= ' ' || *p == 0x7F) {
			return false;
		}
	}
#ifndef HOST_BUILD // the simulator's stand-in service serves plain http
	if (strncasecmp(url, "https://", 8) != 0) {
		return false;
	}
#endif
	const char *rest = strstr(url, "://");
	return rest && rest[3] && !strstr(rest + 3, "//");
}

// The first of `keys` that holds a real picture address.
static void pick_picture(const json_doc_t *doc, int obj, const char *const *keys, int key_count, char *out,
						 size_t size) {
	out[0] = '\0';
	for (int i = 0; i < key_count && !out[0]; i++) {
		char url[512] = "";
		if (json_obj_str(doc, obj, keys[i], url, sizeof(url)) && real_picture(url)) {
			snprintf(out, size, "%s", url);
		}
	}
}

// ---------------------------------------------------------------------------
// building the list
// ---------------------------------------------------------------------------

typedef struct {
	char name[128];
	long long id;
	long fans;
	char picture[512];
	double score;
	char similar_to[DISCOVER_SIMILAR_MAX][128];
	int similar_count;
} candidate_t;

static bool name_in(const char (*names)[128], int count, const char *name) {
	for (int i = 0; i < count; i++) {
		if (strcasecmp(names[i], name) == 0) {
			return true;
		}
	}
	return false;
}

typedef struct {
	char (*names)[256];
	int count;
} known_artists_t;

static bool collect_artist(const char *name, const char *path, const char *artist, void *user) {
	(void)path;
	(void)artist;
	known_artists_t *known = user;
	snprintf(known->names[known->count], sizeof(known->names[0]), "%s", name);
	return ++known->count < KNOWN_MAX;
}

static bool known_has(const char (*known)[256], int count, const char *name) {
	for (int i = 0; i < count; i++) {
		if (strcasecmp(known[i], name) == 0) {
			return true;
		}
	}
	return false;
}

static int candidate_cmp(const void *a, const void *b) {
	const candidate_t *x = a, *y = b;
	// Close to several of the seeds beats very close to one.
	if (x->score != y->score) {
		return x->score < y->score ? 1 : -1;
	}
	return strcasecmp(x->name, y->name);
}

// A name worth searching for: tags without an artist are no seed.
static bool usable_name(const char *name) {
	static const char *const NOBODY[] = {"unknown", "unknown artist", "<unknown>", "various artists", "various", "va"};
	if (!name || !name[0]) {
		return false;
	}
	for (size_t i = 0; i < sizeof(NOBODY) / sizeof(NOBODY[0]); i++) {
		if (strcasecmp(name, NOBODY[i]) == 0) {
			return false;
		}
	}
	return true;
}

static int add_seed(char (*seeds)[128], int count, int max, const char *name) {
	if (count >= max || !usable_name(name) || name_in((const char (*)[128])seeds, count, name)) {
		return count;
	}
	snprintf(seeds[count], 128, "%s", name);
	return count + 1;
}

// The artists played most on this device: the last month first, as that is
// the taste of the moment, then filled up from all time.
static int played_seeds(char (*seeds)[128], int max) {
	listening_stats_t *stats = malloc(sizeof(*stats));
	if (!stats) {
		return 0;
	}
	static const stats_period_t PERIODS[] = {STATS_MONTH, STATS_ALL};
	int count = 0;
	for (size_t p = 0; p < sizeof(PERIODS) / sizeof(PERIODS[0]) && count < max; p++) {
		library_stats_read(PERIODS[p], time(NULL), stats);
		for (int i = 0; i < stats->counts[STATS_ARTISTS]; i++) {
			count = add_seed(seeds, count, max, stats->ranks[STATS_ARTISTS][i].title);
		}
	}
	free(stats);
	return count;
}

// A handful of the card's artists, picked at random, for a device that has
// counted no plays yet.
static int card_seeds(char (*seeds)[128], int max, const char (*known)[256], int known_count) {
	int count = 0;
	unsigned seed = (unsigned)time(NULL) ^ (unsigned)known_count;
	for (int tries = 0; tries < max * 6 && known_count > 0 && count < max; tries++) {
		count = add_seed(seeds, count, max, known[rand_r(&seed) % (unsigned)known_count]);
	}
	return count;
}

// The catalogue's number for an artist name, 0 when it does not know it. Among
// the first answers the one spelt the same wins; otherwise the first, which
// covers a missing accent or a slightly different spelling in the tags.
static long long find_artist(const char *name, char *why, size_t why_size, bool *reached) {
	char encoded[600];
	http_url_encode(name, encoded, sizeof(encoded));
	json_doc_t doc;
	char *body;
	if (!api_get(&doc, &body, why, why_size, reached, "/search/artist?q=%s&limit=5", encoded)) {
		return 0;
	}
	int list = json_get(&doc, json_root(&doc), "data");
	int n = json_len(&doc, list);
	long long id = 0;
	for (int i = 0; i < n; i++) {
		int a = json_at(&doc, list, i);
		char found[128] = "";
		json_obj_str(&doc, a, "name", found, sizeof(found));
		long long this_id = json_obj_llong(&doc, a, "id", 0);
		if (this_id <= 0) {
			continue;
		}
		if (strcasecmp(found, name) == 0) {
			id = this_id;
			break;
		}
		if (!id) {
			id = this_id;
		}
	}
	json_free(&doc);
	free(body);
	return id;
}

// The artist's best known track with its length, and the cover of the album it
// is on; the artist's own picture when there is no cover.
static void fill_details(discover_rec_t *rec, const candidate_t *c) {
	json_doc_t doc;
	char *body;
	char why[160];
	bool reached;
	if (api_get(&doc, &body, why, sizeof(why), &reached, "/artist/%lld/top?limit=1", c->id)) {
		int track = json_path(&doc, json_root(&doc), "data.0");
		if (track >= 0) {
			json_obj_str(&doc, track, "title", rec->track, sizeof(rec->track));
			rec->duration = (int)json_obj_long(&doc, track, "duration", 0);
			int album = json_get(&doc, track, "album");
			if (album >= 0) {
				static const char *const COVERS[] = {"cover_big", "cover_xl", "cover_medium"};
				pick_picture(&doc, album, COVERS, 3, rec->image, sizeof(rec->image));
				if (rec->image[0]) {
					json_obj_str(&doc, album, "title", rec->album, sizeof(rec->album));
				}
			}
		}
		json_free(&doc);
		free(body);
	} else {
		printf("discover: top track of %s: %s\n", rec->artist, why);
	}
	if (!rec->image[0]) {
		snprintf(rec->image, sizeof(rec->image), "%s", c->picture);
	}
}

// Fills in the list one card at a time, so the page shows them as they come.
static void publish_detailed(const candidate_t *picks, int count) {
	for (int i = 0; i < count && !stale(); i++) {
		discover_rec_t rec;
		memset(&rec, 0, sizeof(rec));
		snprintf(rec.artist, sizeof(rec.artist), "%.127s", picks[i].name);
		rec.listeners = picks[i].fans;
		rec.similar_count = picks[i].similar_count;
		memcpy(rec.similar_to, picks[i].similar_to, sizeof(rec.similar_to));
		fill_details(&rec, &picks[i]);
		pthread_mutex_lock(&lock);
		if (i < DISCOVER_MAX && generation == build_generation) {
			recs[i] = rec;
			rec_count = i + 1;
			bump_locked();
		}
		pthread_mutex_unlock(&lock);
	}
}

static void finish(discover_state_t final, const char *why) {
	pthread_mutex_lock(&lock);
	if (generation != build_generation) {
		pthread_mutex_unlock(&lock);
		return;
	}
	state = final;
	snprintf(why_text, sizeof(why_text), "%s", why ? why : "");
	bump_locked();
	pthread_mutex_unlock(&lock);
}

static bool shown_lately(const char *name) {
	return name_in((const char (*)[128])recent, recent_count, name);
}

static void note_shown(const char *name) {
	if (shown_lately(name)) {
		return;
	}
	snprintf(recent[recent_next], sizeof(recent[0]), "%s", name);
	recent_next = (recent_next + 1) % RECENT_MAX;
	if (recent_count < RECENT_MAX) {
		recent_count++;
	}
}

// ---------------------------------------------------------------------------
// the kept list, beside the configuration
// ---------------------------------------------------------------------------

static void cache_path(char *out, size_t size) {
	const char *cfg = config_path();
	const char *slash = cfg ? strrchr(cfg, '/') : NULL;
	if (slash && slash != cfg) {
		snprintf(out, size, "%.*s/discover.txt", (int)(slash - cfg), cfg);
	} else {
		snprintf(out, size, "/tmp/discover.txt");
	}
}

static void clean_field(char *s) {
	for (; *s; s++) {
		if (*s == '\t' || *s == '\n' || *s == '\r') {
			*s = ' ';
		}
	}
}

static void cache_save(void) {
	char path[512], tmp[520];
	cache_path(path, sizeof(path));
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "w");
	if (!f) {
		return;
	}
	fprintf(f, "%s\t%lld\n", CACHE_VERSION, kept_when);
	for (int i = 0; i < kept_count; i++) {
		discover_rec_t r = kept[i];
		clean_field(r.artist);
		clean_field(r.track);
		clean_field(r.album);
		clean_field(r.image);
		fprintf(f, "%s\t%s\t%s\t%s\t%ld\t%d", r.artist, r.track, r.album, r.image, r.listeners, r.duration);
		for (int s = 0; s < r.similar_count; s++) {
			clean_field(r.similar_to[s]);
			fprintf(f, "\t%s", r.similar_to[s]);
		}
		fputc('\n', f);
	}
	bool ok = fflush(f) == 0;
	ok = fclose(f) == 0 && ok;
	if (ok) {
		rename(tmp, path);
	} else {
		remove(tmp);
	}
}

// The next tab-separated field of *line, cut in place.
static char *next_field(char **line) {
	if (!*line) {
		return NULL;
	}
	char *start = *line;
	char *tab = strchr(start, '\t');
	if (tab) {
		*tab = '\0';
		*line = tab + 1;
	} else {
		*line = NULL;
	}
	return start;
}

static void cache_load(void) {
	kept_loaded = true;
	char path[512];
	cache_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}
	char line[2048];
	if (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		char *p = line;
		char *version = next_field(&p);
		char *when = next_field(&p);
		if (version && strcmp(version, CACHE_VERSION) == 0 && when) {
			kept_when = atoll(when);
			while (kept_count < DISCOVER_MAX && fgets(line, sizeof(line), f)) {
				line[strcspn(line, "\r\n")] = '\0';
				p = line;
				discover_rec_t *r = &kept[kept_count];
				memset(r, 0, sizeof(*r));
				char *fields[6];
				bool whole = true;
				for (int i = 0; i < 6; i++) {
					fields[i] = next_field(&p);
					whole = whole && fields[i];
				}
				if (!whole || !fields[0][0]) {
					continue;
				}
				snprintf(r->artist, sizeof(r->artist), "%.127s", fields[0]);
				snprintf(r->track, sizeof(r->track), "%.191s", fields[1]);
				snprintf(r->album, sizeof(r->album), "%.191s", fields[2]);
				if (real_picture(fields[3])) {
					snprintf(r->image, sizeof(r->image), "%.511s", fields[3]);
				}
				r->listeners = atol(fields[4]);
				r->duration = atoi(fields[5]);
				char *s;
				while (r->similar_count < DISCOVER_SIMILAR_MAX && (s = next_field(&p))) {
					snprintf(r->similar_to[r->similar_count++], 128, "%.127s", s);
				}
				kept_count++;
			}
		}
	}
	fclose(f);
}

// ---------------------------------------------------------------------------
// the worker
// ---------------------------------------------------------------------------

static void build(const char *seed_artist, bool force) {
	bool personal = !seed_artist[0];

	if (personal) {
		if (!kept_loaded) {
			cache_load();
		}
		long long now = (long long)time(NULL);
		if (!force && kept_count > 0 && now >= kept_when && now - kept_when < CACHE_SECS) {
			pthread_mutex_lock(&lock);
			if (generation == build_generation) {
				memcpy(recs, kept, sizeof(kept[0]) * (size_t)kept_count);
				rec_count = kept_count;
			}
			pthread_mutex_unlock(&lock);
			for (int i = 0; i < kept_count; i++) {
				note_shown(kept[i].artist);
			}
			finish(DISCOVER_READY, NULL);
			return;
		}
	}

	static char seeds[SEEDS_MAX][128];
	int seed_count = 0;
	char (*known)[256] = NULL;
	int known_count = 0;

	if (personal) {
		known = malloc((size_t)KNOWN_MAX * sizeof(known[0]));
		if (known) {
			known_artists_t artists = {.names = known};
			library_for_each(LIBRARY_LIST_ARTISTS, LIBRARY_FILTER_NONE, NULL, collect_artist, &artists);
			known_count = artists.count;
		}
		seed_count = played_seeds(seeds, SEEDS_MAX);
		if (seed_count == 0) {
			seed_count = card_seeds(seeds, SEEDS_MAX, (const char (*)[256])known, known_count);
		}
		if (seed_count == 0) {
			free(known);
			finish(DISCOVER_NO_HISTORY, NULL);
			return;
		}
	} else {
		snprintf(seeds[0], sizeof(seeds[0]), "%s", seed_artist);
		seed_count = 1;
	}

#ifndef HOST_BUILD // the simulator goes out through the computer's network
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	if (wifi.state != WIFI_STATE_CONNECTED) {
		free(known);
		finish(DISCOVER_FAILED, "Wi-Fi");
		return;
	}
#endif

	static candidate_t cands[CANDIDATES_MAX];
	int cand_count = 0;
	char why[160] = "";
	bool any_answer = false;
	int unreached = 0;
	for (int s = 0; s < seed_count && !stale(); s++) {
		bool reached = false;
		long long id = find_artist(seeds[s], why, sizeof(why), &reached);
		json_doc_t doc;
		char *body;
		if (id > 0 && !api_get(&doc, &body, why, sizeof(why), &reached, "/artist/%lld/related?limit=%d", id,
							   SIMILAR_PER_SEED)) {
			id = 0;
		}
		if (id <= 0) {
			if (reached) {
				any_answer = true;
				unreached = 0;
				printf("discover: nothing for %s\n", seeds[s]);
			} else if (++unreached >= 2) {
				// No line to the service: the remaining seeds would each wait
				// out the same timeout.
				printf("discover: giving up: %s\n", why);
				break;
			}
			continue;
		}
		any_answer = true;
		unreached = 0;
		int list = json_get(&doc, json_root(&doc), "data");
		int n = json_len(&doc, list);
		for (int i = 0; i < n; i++) {
			int a = json_at(&doc, list, i);
			char name[128] = "";
			long long artist_id = json_obj_llong(&doc, a, "id", 0);
			if (!json_obj_str(&doc, a, "name", name, sizeof(name)) || !name[0] || artist_id <= 0) {
				continue;
			}
			if (name_in((const char (*)[128])seeds, seed_count, name) ||
				known_has((const char (*)[256])known, known_count, name)) {
				continue;
			}
			candidate_t *c = NULL;
			for (int k = 0; k < cand_count && !c; k++) {
				if (cands[k].id == artist_id) {
					c = &cands[k];
				}
			}
			if (!c) {
				if (cand_count >= CANDIDATES_MAX) {
					continue;
				}
				c = &cands[cand_count++];
				memset(c, 0, sizeof(*c));
				snprintf(c->name, sizeof(c->name), "%s", name);
				c->id = artist_id;
				c->fans = json_obj_long(&doc, a, "nb_fan", 0);
				static const char *const PICTURES[] = {"picture_big", "picture_xl", "picture_medium"};
				pick_picture(&doc, a, PICTURES, 3, c->picture, sizeof(c->picture));
			}
			// The service lists the nearest first and gives no figure, so the
			// place in the list is the closeness: 1 for the first, falling.
			c->score += 1.0 - 0.03 * i;
			// With one seed every card would name the same artist: the page
			// says it once above the list instead.
			if (personal && c->similar_count < DISCOVER_SIMILAR_MAX) {
				snprintf(c->similar_to[c->similar_count++], 128, "%.127s", seeds[s]);
			}
		}
		json_free(&doc);
		free(body);
	}
	free(known);
	if (!any_answer) {
		finish(DISCOVER_FAILED, why);
		return;
	}
	qsort(cands, (size_t)cand_count, sizeof(cands[0]), candidate_cmp);
	printf("discover: %d seed(s), %d candidate(s)\n", seed_count, cand_count);

	// A forced personal reload moves on to artists not shown lately, and starts
	// over once too few are left.
	static candidate_t picks[DISCOVER_MAX];
	int count = 0;
	if (personal && force) {
		for (int i = 0; i < cand_count && count < DISCOVER_MAX; i++) {
			if (!shown_lately(cands[i].name)) {
				picks[count++] = cands[i];
			}
		}
		if (count < DISCOVER_MAX / 2) {
			recent_count = recent_next = 0;
			count = 0;
		}
	}
	if (count == 0) {
		count = cand_count < DISCOVER_MAX ? cand_count : DISCOVER_MAX;
		memcpy(picks, cands, sizeof(cands[0]) * (size_t)count);
	}
	publish_detailed(picks, count);

	if (personal && count > 0 && !stale()) {
		pthread_mutex_lock(&lock);
		memcpy(kept, recs, sizeof(recs[0]) * (size_t)rec_count);
		kept_count = rec_count;
		pthread_mutex_unlock(&lock);
		kept_when = (long long)time(NULL);
		cache_save();
		for (int i = 0; i < kept_count; i++) {
			note_shown(kept[i].artist);
		}
	}
	finish(DISCOVER_READY, NULL);
}

static void *worker_main(void *arg) {
	(void)arg;
	for (;;) {
		pthread_mutex_lock(&lock);
		while (!request_waiting) {
			working = false;
			pthread_cond_wait(&wake, &lock);
		}
		working = true;
		request_waiting = false;
		char seed[128];
		snprintf(seed, sizeof(seed), "%s", request_seed);
		bool force = request_force;
		build_generation = generation;
		pthread_mutex_unlock(&lock);

		build(seed, force);
	}
	return NULL;
}

void discover_request(const char *seed_artist, bool force) {
	pthread_mutex_lock(&lock);
	if (!started) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, worker_main, NULL) != 0) {
			pthread_mutex_unlock(&lock);
			return;
		}
		pthread_detach(thread);
		started = true;
	}
	snprintf(request_seed, sizeof(request_seed), "%s", seed_artist ? seed_artist : "");
	snprintf(current_seed, sizeof(current_seed), "%s", request_seed);
	request_force = force;
	request_waiting = true;
	generation++;
	rec_count = 0;
	state = DISCOVER_LOADING;
	why_text[0] = '\0';
	bump_locked();
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
}

unsigned discover_serial(void) {
	pthread_mutex_lock(&lock);
	unsigned s = serial;
	pthread_mutex_unlock(&lock);
	return s;
}

bool discover_busy(void) {
	pthread_mutex_lock(&lock);
	bool busy = working || request_waiting;
	pthread_mutex_unlock(&lock);
	return busy;
}

int discover_get(discover_rec_t *out, int max, discover_state_t *state_out, char *why, size_t why_size,
				 char *seed_out, size_t seed_size) {
	pthread_mutex_lock(&lock);
	int n = rec_count < max ? rec_count : max;
	if (n > 0) {
		memcpy(out, recs, sizeof(recs[0]) * (size_t)n);
	}
	if (state_out) {
		*state_out = state;
	}
	if (why) {
		snprintf(why, why_size, "%s", why_text);
	}
	if (seed_out) {
		snprintf(seed_out, seed_size, "%s", current_seed);
	}
	pthread_mutex_unlock(&lock);
	return n;
}
