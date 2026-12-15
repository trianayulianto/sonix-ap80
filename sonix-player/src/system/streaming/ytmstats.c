#include "ytmstats.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/system/net/http.h"
#include "src/system/streaming/ytm.h"

// Four slots: the current track plus the two the prefetch keeps ready, with one
// to spare when a track change happens while the old entry is still armed.
#define ARM_SLOTS 4

#define REPORT_TIMEOUT_SECS 15
#define REPORT_BODY_LIMIT (64 * 1024)
// A tap that started and stopped is not a play, and not worth a request.
#define REPORT_MIN_SECS 5
#define CPN_LEN 16 // the client playback nonce YouTube's own player sends

static const char CPN_ALPHABET[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";

// The armed tracks: a cache path and the two URLs from its player response.
// Written by the download/prefetch workers, read by the GUI thread's tick.
static struct {
	pthread_mutex_t lock;
	char path[ARM_SLOTS][512];
	char play[ARM_SLOTS][YTM_URL_MAX];
	char watch[ARM_SLOTS][YTM_URL_MAX];
	int next;
} arms = {.lock = PTHREAD_MUTEX_INITIALIZER};

static struct {
	char path[512];
	unsigned generation;
	bool started; // the playback ping went out
	bool have_watch;
	int position;
	char cpn[CPN_LEN + 1];
	char watch_url[YTM_URL_MAX];
} cur; // GUI thread only

typedef struct {
	char *url;
} ping_job_t;

static bool find_arm(const char *path, char *play, size_t play_size, char *watch, size_t watch_size) {
	bool found = false;
	pthread_mutex_lock(&arms.lock);
	for (int i = 0; i < ARM_SLOTS; i++) {
		if (arms.path[i][0] && strcmp(arms.path[i], path) == 0) {
			snprintf(play, play_size, "%s", arms.play[i]);
			snprintf(watch, watch_size, "%s", arms.watch[i]);
			found = true;
			break;
		}
	}
	pthread_mutex_unlock(&arms.lock);
	return found;
}

void ytmstats_arm(const char *path, const char *play_url, const char *watch_url) {
	if (!path || !path[0] || (!play_url && !watch_url)) {
		return;
	}
	if (!ytm_cookie_logged_in()) {
		return; // signed out: nothing to report to
	}
	pthread_mutex_lock(&arms.lock);
	int slot = arms.next;
	arms.next = (arms.next + 1) % ARM_SLOTS;
	snprintf(arms.path[slot], sizeof(arms.path[slot]), "%s", path);
	snprintf(arms.play[slot], sizeof(arms.play[slot]), "%s", play_url ? play_url : "");
	snprintf(arms.watch[slot], sizeof(arms.watch[slot]), "%s", watch_url ? watch_url : "");
	pthread_mutex_unlock(&arms.lock);
}

static void make_cpn(char *out) {
	static bool seeded;
	if (!seeded) {
		srand((unsigned)time(NULL) ^ (unsigned)getpid());
		seeded = true;
	}
	for (int i = 0; i < CPN_LEN; i++) {
		out[i] = CPN_ALPHABET[rand() & 63];
	}
	out[CPN_LEN] = '\0';
}

static void *ping_thread(void *arg) {
	ping_job_t *job = arg;
	ytm_auth_t auth;
	char headers[YTM_AUTH_COOKIE_MAX + 64];
	// Checked here, not when queued: the session may have been signed out in
	// between, and an unsigned ping would not reach the account anyway.
	//
	// Cookie only, no SAPISIDHASH: these are not InnerTube calls. YouTube's
	// own player hits them from www.youtube.com, and yt-dlp's --mark-watched
	// sends the same cookie without signing it.
	if (ytm_auth_copy(&auth) && auth.cookie[0]) {
		snprintf(headers, sizeof(headers), "Cookie: %s\r\n", auth.cookie);
		http_req_t req = {0};
		req.method = "GET";
		req.no_redirect = true;
		req.extra_headers = headers;
		req.allow_empty_body = true;
		char *body = NULL;
		size_t len = 0;
		int status = 0;
		if (http_request(job->url, &req, &body, &len, REPORT_BODY_LIMIT, REPORT_TIMEOUT_SECS, &status)) {
			if (status >= 400) {
				printf("ytmstats: report refused with %d\n", status);
			}
		} else {
			printf("ytmstats: report failed: %s\n", http_last_error());
		}
		free(body);
	}
	free(job->url);
	free(job);
	return NULL;
}

// One ping, on its own detached thread: never waits, never touches playback.
static void send_report(const char *base, const char *extra) {
	// These URLs come from the player response, not from a local constant.
	// Never attach the account cookie to an arbitrary playback host.
	if (!base || (strstr(base, "https://www.youtube.com/") != base &&
				  strstr(base, "https://music.youtube.com/") != base &&
				  strstr(base, "https://youtube.com/") != base)) {
		return;
	}
	ping_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	size_t need = strlen(base) + strlen(extra) + 96;
	job->url = malloc(need);
	if (!job->url) {
		free(job);
		return;
	}
	snprintf(job->url, need, "%s%cver=2&%s", base, strchr(base, '?') ? '&' : '?', extra);
	pthread_t thread;
	if (pthread_create(&thread, NULL, ping_thread, job) != 0) {
		free(job->url);
		free(job);
		return;
	}
	pthread_detach(thread);
}

static void report_play(const char *base, const char *cpn) {
	char extra[96];
	snprintf(extra, sizeof(extra), "cpn=%s&cmt=0&el=detailpage", cpn);
	send_report(base, extra);
}

static void report_watch(const char *base, const char *cpn, int seconds) {
	if (seconds < REPORT_MIN_SECS) {
		return;
	}
	char extra[160];
	snprintf(extra, sizeof(extra), "cpn=%s&cmt=%d&el=detailpage&st=0&et=%d", cpn, seconds, seconds);
	send_report(base, extra);
}

static void end_play(void) {
	if (cur.started) {
		report_watch(cur.have_watch ? cur.watch_url : "", cur.cpn, cur.position);
	}
	memset(&cur, 0, sizeof(cur));
}

static void start_play(const char *path, unsigned generation) {
	char play[YTM_URL_MAX];
	char watch[YTM_URL_MAX];
	if (!find_arm(path, play, sizeof(play), watch, sizeof(watch))) {
		return; // not a YouTube Music cache file, or the entry was reused
	}
	snprintf(cur.path, sizeof(cur.path), "%s", path);
	cur.generation = generation;
	cur.position = 0;
	cur.have_watch = watch[0] != '\0';
	snprintf(cur.watch_url, sizeof(cur.watch_url), "%s", watch);
	make_cpn(cur.cpn);
	// The playback ping is sent on the first tick that reports this file as
	// playing, so a prefetched track armed but never played stays quiet.
	if (play[0]) {
		report_play(play, cur.cpn);
		cur.started = true;
	}
}

void ytmstats_note_play(const char *path, unsigned generation, bool playing, int position) {
	path = path ? path : "";
	bool same = cur.path[0] && cur.generation == generation && strcmp(cur.path, path) == 0;
	if (!same) {
		end_play();
		if (path[0] && playing) {
			start_play(path, generation);
		}
	} else if (playing && !cur.started) {
		// A resumed file that arrived armed after it had started: the tick
		// that first saw it may have been paused.
		char play[YTM_URL_MAX];
		char watch[YTM_URL_MAX];
		if (find_arm(path, play, sizeof(play), watch, sizeof(watch))) {
			cur.have_watch = watch[0] != '\0';
			snprintf(cur.watch_url, sizeof(cur.watch_url), "%s", watch);
			make_cpn(cur.cpn);
			if (play[0]) {
				report_play(play, cur.cpn);
				cur.started = true;
			}
		}
	}
	if (cur.path[0]) {
		cur.position = position;
	}
}
