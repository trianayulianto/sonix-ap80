#include "ytm_auth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "src/system/core/json.h"
#include "src/system/core/sha1.h"

// A browser.json is bigger than the cookie it holds (User-Agent, Accept...),
// but not by much; 32 KiB is a ceiling, not an expectation.
#define IMPORT_MAX 32768

static void set_why(char *why, size_t size, const char *text) {
	if (why && size) {
		snprintf(why, size, "%s", text);
	}
}

static void trim(char *s) {
	char *start = s;
	while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
		start++;
	}
	if (start != s) {
		memmove(s, start, strlen(start) + 1);
	}
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
		s[--n] = '\0';
	}
}

// The value of cookie `name`, or NULL. `__Secure-3PAPISID` is what the web
// client signs with; `SAPISID` is the same value under the older name and is
// accepted when the secure one is missing, as ytmusicapi does.
static const char *cookie_value(const char *cookie, const char *name) {
	size_t want = strlen(name);
	const char *p = cookie;
	while (*p) {
		while (*p == ';' || *p == ' ') {
			p++;
		}
		const char *end = strchr(p, ';');
		if (!end) {
			end = p + strlen(p);
		}
		const char *eq = memchr(p, '=', (size_t)(end - p));
		if (eq) {
			size_t n = (size_t)(eq - p);
			while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) {
				n--;
			}
			if (n == want && memcmp(p, name, want) == 0) {
				return eq + 1;
			}
		}
		p = end;
	}
	return NULL;
}

static bool take_value(const char *value, const char *end, char *out, size_t size) {
	while (*value == ' ' || *value == '\t' || *value == '"') {
		value++;
	}
	while (end > value && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '"')) {
		end--;
	}
	size_t n = (size_t)(end - value);
	if (n == 0 || n >= size) {
		return false;
	}
	memcpy(out, value, n);
	out[n] = '\0';
	return true;
}

bool ytm_auth_from_cookie(const char *cookie, ytm_auth_t *out, char *why, size_t why_size) {
	if (why && why_size) {
		why[0] = '\0';
	}
	if (!cookie || !out) {
		set_why(why, why_size, "no cookie");
		return false;
	}

	char value[YTM_AUTH_COOKIE_MAX];
	if (strlen(cookie) >= sizeof(value)) {
		set_why(why, why_size, "the cookie is too long");
		return false;
	}
	snprintf(value, sizeof(value), "%s", cookie);
	trim(value);
	if (strncasecmp(value, "cookie:", 7) == 0) {
		memmove(value, value + 7, strlen(value + 7) + 1);
		trim(value);
	}
	if (!value[0]) {
		set_why(why, why_size, "the file holds no cookie");
		return false;
	}
	if (strchr(value, '\n') || strchr(value, '\r')) {
		set_why(why, why_size, "the cookie spans more than one line");
		return false;
	}

	const char *sapisid = cookie_value(value, "__Secure-3PAPISID");
	if (!sapisid) {
		sapisid = cookie_value(value, "SAPISID");
	}
	if (!sapisid) {
		set_why(why, why_size, "the cookie has no __Secure-3PAPISID or SAPISID");
		return false;
	}

	memset(out, 0, sizeof(*out));
	snprintf(out->cookie, sizeof(out->cookie), "%s", value);
	const char *end = strchr(sapisid, ';');
	if (!end) {
		end = sapisid + strlen(sapisid);
	}
	if (!take_value(sapisid, end, out->sapisid, sizeof(out->sapisid))) {
		set_why(why, why_size, "the __Secure-3PAPISID value is empty or too long");
		return false;
	}
	return true;
}

bool ytm_auth_read_file(const char *path, ytm_auth_t *out, char *why, size_t why_size) {
	if (why && why_size) {
		why[0] = '\0';
	}
	FILE *f = path ? fopen(path, "rb") : NULL;
	if (!f) {
		set_why(why, why_size, "cannot open the session file");
		return false;
	}
	char *text = malloc(IMPORT_MAX);
	if (!text) {
		fclose(f);
		set_why(why, why_size, "out of memory");
		return false;
	}
	size_t got = fread(text, 1, IMPORT_MAX - 1, f);
	bool too_big = !feof(f);
	fclose(f);
	text[got] = '\0';
	if (too_big) {
		free(text);
		set_why(why, why_size, "the session file is too big");
		return false;
	}

	char *p = text;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
		p++;
	}
	bool ok;
	if (*p == '{') {
		json_doc_t doc;
		if (!json_parse(text, &doc)) {
			free(text);
			set_why(why, why_size, "the session file is not valid JSON");
			return false;
		}
		char cookie[YTM_AUTH_COOKIE_MAX];
		int root = json_root(&doc);
		ok = (json_obj_str(&doc, root, "Cookie", cookie, sizeof(cookie)) ||
			  json_obj_str(&doc, root, "cookie", cookie, sizeof(cookie))) &&
			 cookie[0];
		json_free(&doc);
		if (!ok) {
			free(text);
			set_why(why, why_size, "the JSON has no Cookie field");
			return false;
		}
		ok = ytm_auth_from_cookie(cookie, out, why, why_size);
	} else {
		ok = ytm_auth_from_cookie(text, out, why, why_size);
	}
	free(text);
	return ok;
}

bool ytm_auth_headers(const ytm_auth_t *auth, long now, char *out, size_t size) {
	if (out && size) {
		out[0] = '\0';
	}
	if (!auth || !auth->cookie[0] || !auth->sapisid[0] || !out || size == 0) {
		return false;
	}
	char input[YTM_AUTH_SAPISID_MAX + 64];
	int n = snprintf(input, sizeof(input), "%ld %s " YTM_AUTH_ORIGIN, now, auth->sapisid);
	if (n < 0 || (size_t)n >= sizeof(input)) {
		return false;
	}
	char hex[SHA1_HEX_LEN];
	sha1_hex(input, (size_t)n, hex);
	int written = snprintf(out, size, "Cookie: %s\r\nAuthorization: SAPISIDHASH %ld_%s\r\nX-Goog-AuthUser: 0\r\n",
						   auth->cookie, now, hex);
	return written > 0 && (size_t)written < size;
}
