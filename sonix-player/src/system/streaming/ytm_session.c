#include "ytm_session.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/system.h"

static pthread_mutex_t session_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static ytm_auth_t session;
static ytm_oauth_token_t oauth;
static bool session_refused;
static unsigned generation, login_generation;
static char display_name[YTM_NAME_MAX];

// The two names the account session can be dropped in as. See
// ytm_import_session(). ytmusicapi writes browser.json; the longer name is
// what the instructions used to ask for and still works.
#define IMPORT_JSON "browser.json"
#define IMPORT_JSON_LONG "ytmusic-browser.json"
#define IMPORT_COOKIE "ytmusic-cookie.txt"

#define SESSION_FILE "ytmusic_session.ini"

static void session_path(char *out, size_t size) {
	out[0] = '\0';
	const char *cfg = config_path();
	if (!cfg || !cfg[0]) {
		return;
	}
	const char *slash = strrchr(cfg, '/');
	if (slash) {
		snprintf(out, size, "%.*s/%s", (int)(slash - cfg), cfg, SESSION_FILE);
	} else {
		snprintf(out, size, "%s", SESSION_FILE);
	}
}

// Commit only complete sessions. A refused cookie, interrupted exchange or
// failed save must not replace a working login on the card.
static bool save_locked(const ytm_auth_t *cookie, const ytm_oauth_token_t *token) {
	char path[600], tmp[640];
	session_path(path, sizeof(path));
	if (!path[0]) {
		return false;
	}
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	int fd = open(tmp, O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW, 0600);
	if (fd < 0) {
		return false;
	}
	int n;
	if (token) {
		n = dprintf(fd, "access_token=%s\nrefresh_token=%s\nexpires_at=%ld\nuser=YouTube\n",
					token->access, token->refresh, token->expires_at);
	} else {
		n = dprintf(fd, "cookie=%s\nuser=%s\n", cookie ? cookie->cookie : "", cookie ? "YouTube" : "");
	}
	bool ok = n > 0 && fsync(fd) == 0;
	if (close(fd) != 0 || !ok || rename(tmp, path) != 0) {
		remove(tmp);
		return false;
	}
	return true;
}

static void clear_locked(void) {
	generation++;
	login_generation++;
	memset(&session, 0, sizeof(session));
	memset(&oauth, 0, sizeof(oauth));
	session_refused = false;
	display_name[0] = '\0';
}

// At startup, before worker threads. Accept the original cookie format and
// main's token format, never a mixture of both.
void ytm_session_load(void) {
	clear_locked();
	char path[600];
	session_path(path, sizeof(path));
	FILE *f = path[0] ? fopen(path, "r") : NULL;
	if (!f) {
		return;
	}
	char line[YTM_AUTH_COOKIE_MAX + 64];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		char *v = strchr(line, '=');
		if (!v) {
			continue;
		}
		*v++ = '\0';
		if (!strcmp(line, "cookie") && v[0]) {
			ytm_auth_from_cookie(v, &session, NULL, 0);
		} else if (!strcmp(line, "access_token") && strlen(v) < sizeof(oauth.access)) {
			strcpy(oauth.access, v);
		} else if (!strcmp(line, "refresh_token") && strlen(v) < sizeof(oauth.refresh)) {
			strcpy(oauth.refresh, v);
		} else if (!strcmp(line, "expires_at")) {
			oauth.expires_at = strtol(v, NULL, 10);
		} else if (!strcmp(line, "user") && strlen(v) < sizeof(display_name)) {
			strcpy(display_name, v);
		}
	}
	fclose(f);
	if (session.sapisid[0] || !ytm_can_sign_in() || !oauth.refresh[0]) {
		memset(&oauth, 0, sizeof(oauth));
	}
}

bool ytm_logged_in(void) {
	pthread_mutex_lock(&session_lock);
	bool active = !session_refused && (session.sapisid[0] || oauth.refresh[0]);
	pthread_mutex_unlock(&session_lock);
	return active;
}

bool ytm_oauth_logged_in(void) {
	pthread_mutex_lock(&session_lock);
	bool active = !session_refused && oauth.refresh[0];
	pthread_mutex_unlock(&session_lock);
	return active;
}

bool ytm_cookie_copy(ytm_auth_t *out, unsigned *version) {
	pthread_mutex_lock(&session_lock);
	bool active = !session_refused && session.sapisid[0];
	if (version) {
		*version = generation;
	}
	if (out) {
		if (active) {
			*out = session;
		} else {
			memset(out, 0, sizeof(*out));
		}
	}
	pthread_mutex_unlock(&session_lock);
	return active;
}

bool ytm_cookie_logged_in(void) { return ytm_cookie_copy(NULL, NULL); }
bool ytm_auth_copy(ytm_auth_t *out) { return out && ytm_cookie_copy(out, NULL); }
const char *ytm_display_name(void) { return display_name; }

unsigned ytm_session_generation(void) {
	pthread_mutex_lock(&session_lock);
	unsigned version = generation;
	pthread_mutex_unlock(&session_lock);
	return version;
}

bool ytm_session_current(unsigned version) {
	pthread_mutex_lock(&session_lock);
	bool current = version == generation && !session_refused;
	pthread_mutex_unlock(&session_lock);
	return current;
}

void ytm_session_refuse(bool bearer, unsigned version) {
	pthread_mutex_lock(&session_lock);
	if (version == generation && (bearer ? oauth.refresh[0] : session.sapisid[0])) {
		session_refused = true;
	}
	pthread_mutex_unlock(&session_lock);
}

void ytm_logout(void) {
	pthread_mutex_lock(&session_lock);
	clear_locked();
	save_locked(NULL, NULL);
	pthread_mutex_unlock(&session_lock);
}

void ytm_login_cancel(void) {
	pthread_mutex_lock(&session_lock);
	login_generation++;
	pthread_mutex_unlock(&session_lock);
}

bool ytm_login_begin(ytm_login_t *code) {
	ytm_set_error("%s", "");
	memset(code, 0, sizeof(*code));
	pthread_mutex_lock(&session_lock);
	code->generation = ++login_generation;
	pthread_mutex_unlock(&session_lock);
	return ytm_oauth_begin(code);
}

ytm_login_state_t ytm_login_poll(ytm_login_t *code) {
	ytm_set_error("%s", "");
	const char *error = tr("ytm_sign_in_failed");
	ytm_oauth_token_t token = {0};
	pthread_mutex_lock(&session_lock);
	bool current = code->generation == login_generation;
	pthread_mutex_unlock(&session_lock);
	if (!current) {
		return YTM_LOGIN_EXPIRED;
	}
	ytm_login_state_t state = ytm_oauth_poll(code, &token, &error);
	if (state == YTM_LOGIN_OK) {
		pthread_mutex_lock(&session_lock);
		if (code->generation != login_generation) {
			state = YTM_LOGIN_EXPIRED;
		} else if (!save_locked(NULL, &token)) {
			state = YTM_LOGIN_ERROR;
		} else {
			clear_locked();
			oauth = token;
			strcpy(display_name, "YouTube");
		}
		pthread_mutex_unlock(&session_lock);
	}
	if (state == YTM_LOGIN_ERROR) {
		ytm_set_error("%s", error);
	}
	return state;
}

// Only workers take refresh_lock. Drop session_lock during network I/O so
// neither drawing the home screen nor signing out waits for the server.
bool ytm_session_bearer(char access[YTM_ACCESS_MAX], unsigned version, bool force,
						const char **error, bool *refreshed) {
	bool ok = false;
	*error = tr("ytm_not_signed_in");
	pthread_mutex_lock(&refresh_lock);
	pthread_mutex_lock(&session_lock);
	if (session_refused || !oauth.refresh[0] || version != generation) {
		goto done;
	}
	bool due = !oauth.access[0] || oauth.expires_at <= (long)time(NULL) + 60;
	if (due || (force && !strcmp(access, oauth.access))) {
		if (*refreshed) {
			*error = tr("ytm_login_rejected");
			goto done;
		}
		ytm_oauth_token_t fresh = oauth;
		pthread_mutex_unlock(&session_lock);
		ytm_refresh_t result = ytm_oauth_refresh(fresh.refresh, &fresh, error);
		pthread_mutex_lock(&session_lock);
		if (generation != version || session_refused) {
			goto done;
		}
		if (result != YTM_REFRESH_OK) {
			session_refused = result == YTM_REFRESH_REVOKED;
			goto done;
		}
		if (!save_locked(NULL, &fresh)) {
			*error = tr("ytm_sign_in_failed");
			goto done;
		}
		oauth = fresh;
		*refreshed = true;
	}
	strcpy(access, oauth.access);
	ok = true;
done:
	pthread_mutex_unlock(&session_lock);
	pthread_mutex_unlock(&refresh_lock);
	return ok;
}

// The session file the user dropped on the card, if any, becomes the session.
// Returns false with `why` empty when there is no such file: that is not an
// error, just nothing to import.
//
// Two places are searched: the card's root, which is what Wi-Fi Transfer's
// upload puts a file in, and the folder holding device_config.ini, which is
// the card root on a card-installed player but /usr/data on the stock
// firmware. The first match wins.
bool ytm_import_session(char *why, size_t why_size) {
	pthread_mutex_lock(&session_lock);
	unsigned request = ++login_generation;
	pthread_mutex_unlock(&session_lock);
	if (why && why_size) {
		why[0] = '\0';
	}
	char dirs[2][512];
	int dir_count = 0;
	const char *sd = storage_sd_root();
	if (sd && sd[0]) {
		snprintf(dirs[dir_count++], sizeof(dirs[0]), "%s", sd);
	}
	const char *cfg = config_path();
	if (cfg && cfg[0]) {
		const char *slash = strrchr(cfg, '/');
		if (slash) {
			char dir[512];
			snprintf(dir, sizeof(dir), "%.*s", (int)(slash - cfg), cfg);
			if (dir_count == 0 || strcmp(dir, dirs[0]) != 0) {
				snprintf(dirs[dir_count++], sizeof(dirs[0]), "%s", dir);
			}
		}
	}
	if (dir_count == 0) {
		snprintf(dirs[dir_count++], sizeof(dirs[0]), ".");
	}
	static const char *const NAMES[] = {IMPORT_JSON, IMPORT_JSON_LONG, IMPORT_COOKIE};
	for (int d = 0; d < dir_count; d++) {
		for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
			char path[640];
			snprintf(path, sizeof(path), "%.511s/%s", dirs[d], NAMES[i]);
			if (access(path, F_OK) != 0) {
				continue;
			}
			ytm_auth_t loaded;
			if (!ytm_auth_read_file(path, &loaded, why, why_size)) {
				return false;
			}
			if (!ytm_probe_cookie(&loaded)) {
				if (why && why_size) {
					snprintf(why, why_size, "%s", ytm_last_error());
				}
				return false;
			}
			pthread_mutex_lock(&session_lock);
			bool saved = request == login_generation && save_locked(&loaded, NULL);
			if (saved) {
				clear_locked();
				session = loaded;
				strcpy(display_name, "YouTube");
			}
			pthread_mutex_unlock(&session_lock);
			if (!saved) {
				if (why && why_size) {
					snprintf(why, why_size, "%s", tr("ytm_sign_in_failed"));
				}
				return false;
			}
			// Consumed: a session sitting in the card root is a session any
			// other program that reads the card gets too. The player's own
			// copy is enough.
			remove(path);
			printf("ytmusic: session imported from %s\n", path);
			return true;
		}
	}
	return false;
}
