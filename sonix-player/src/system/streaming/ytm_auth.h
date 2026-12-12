#ifndef YTM_AUTH_H
#define YTM_AUTH_H

#include <stdbool.h>
#include <stddef.h>

// The YouTube Music account session: a browser's Cookie header, and the
// SAPISIDHASH the web client signs each request with.
//
// YouTube's OAuth tokens are minted for the Data API; InnerTube, the API behind
// music.youtube.com, trusts the browser's own session instead. So signing in
// means importing a session exported from a browser -- ytmusicapi's
// browser.json, or the Cookie header on its own -- and sending, per request:
//
//     Cookie: <the browser's cookie>
//     Authorization: SAPISIDHASH <unix time>_<sha1(time + " " + SAPISID + " " + origin)>
//     X-Goog-AuthUser: 0
//
// The hash is recomputed every time: it carries the current minute. This file
// is only the parsing and the signing; ytm.c owns the session file and decides
// when a request is signed.
//
// The origin is fixed. The hash is only valid for the origin it was signed for,
// and every request here goes to music.youtube.com.

#define YTM_AUTH_ORIGIN "https://music.youtube.com"

// A browser session is a few kilobytes; 6 KiB leaves room for the cookie
// without silently truncating one -- a truncated cookie is a broken sign-in
// that looks like a wrong password.
#define YTM_AUTH_COOKIE_MAX 6144
#define YTM_AUTH_SAPISID_MAX 128

typedef struct {
	char cookie[YTM_AUTH_COOKIE_MAX];
	char sapisid[YTM_AUTH_SAPISID_MAX];
} ytm_auth_t;

// Fills `out` from a Cookie header value (an optional leading "Cookie:" is
// accepted, as is a trailing newline from a pasted file). False with `why` set
// when it holds no __Secure-3PAPISID or SAPISID cookie, is too long, or carries
// a line break that would split the header.
bool ytm_auth_from_cookie(const char *cookie, ytm_auth_t *out, char *why, size_t why_size);

// Reads one of the two accepted exports: a ytmusicapi browser.json ("Cookie"
// field, the rest ignored) or a file holding just the Cookie header value.
// False with `why` set when it cannot be read or is not a usable session.
bool ytm_auth_read_file(const char *path, ytm_auth_t *out, char *why, size_t why_size);

// The Cookie/Authorization/AuthUser headers for `now`. False (and empty) when
// the session is not usable. `size` must hold YTM_AUTH_COOKIE_MAX plus room for
// the hash and the field names.
bool ytm_auth_headers(const ytm_auth_t *auth, long now, char *out, size_t size);

#endif /* YTM_AUTH_H */
