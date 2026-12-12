// Checks the cookie session parsing and the SAPISIDHASH header. Pure: no
// network, no player. Run from `make test`.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "src/system/streaming/ytm_auth.h"

static int failures;

#define CHECK(cond)                                                                                            \
	do {                                                                                                       \
		if (!(cond)) {                                                                                         \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                    \
			failures++;                                                                                        \
		}                                                                                                      \
	} while (0)

// The reference hash for the fixed timestamp in this file:
// sha1("1700000000 TEST-SAPISID https://music.youtube.com").
#define HASH_AT_1700000000 "571de27910e9c9de19cc07790c1c47735abdd796"

static char *write_tmp(const char *body) {
	static char path[256];
	snprintf(path, sizeof(path), ".ytm_auth_test_%d", (int)getpid());
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fwrite(body, 1, strlen(body), f);
		fclose(f);
	}
	return path;
}

int main(void) {
	char why[256];
	ytm_auth_t a;

	// A bare Cookie header value.
	CHECK(ytm_auth_from_cookie("SID=x; __Secure-3PAPISID=TEST-SAPISID; PREF=y", &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "TEST-SAPISID") == 0);
	CHECK(strstr(a.cookie, "__Secure-3PAPISID=TEST-SAPISID") != NULL);

	// Quoted values, as some browsers export them.
	CHECK(ytm_auth_from_cookie("SID=x; __Secure-3PAPISID=\"QUOTED\"", &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "QUOTED") == 0);

	// SAPISID is the older name for the same value.
	CHECK(ytm_auth_from_cookie("SID=x; SAPISID=PLAIN", &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "PLAIN") == 0);

	// A leading "Cookie:" (a pasted header) and a trailing newline.
	CHECK(ytm_auth_from_cookie("Cookie: SID=x; __Secure-3PAPISID=ABC\n", &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "ABC") == 0);

	// No SAPISID at all: unusable, and the reason says so.
	memset(why, 0, sizeof(why));
	CHECK(!ytm_auth_from_cookie("SID=x; PREF=y", &a, why, sizeof(why)));
	CHECK(why[0] != '\0');

	// A line break inside the cookie would split the header.
	CHECK(!ytm_auth_from_cookie("SID=x\n__Secure-3PAPISID=ABC", &a, why, sizeof(why)));

	// Too long for the buffer: refused rather than silently truncated.
	char big[YTM_AUTH_COOKIE_MAX + 16];
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	CHECK(!ytm_auth_from_cookie(big, &a, why, sizeof(why)));

	// The headers, against a fixed hash.
	CHECK(ytm_auth_from_cookie("SID=x; __Secure-3PAPISID=TEST-SAPISID", &a, why, sizeof(why)));
	char headers[YTM_AUTH_COOKIE_MAX + 512];
	CHECK(ytm_auth_headers(&a, 1700000000L, headers, sizeof(headers)));
	CHECK(strstr(headers, "Cookie: SID=x; __Secure-3PAPISID=TEST-SAPISID\r\n") == headers);
	CHECK(strstr(headers, "Authorization: SAPISIDHASH 1700000000_" HASH_AT_1700000000 "\r\n") != NULL);
	CHECK(strstr(headers, "X-Goog-AuthUser: 0\r\n") != NULL);

	// Signed out: no headers, and the buffer is cleared.
	memset(&a, 0, sizeof(a));
	strcpy(headers, "junk");
	CHECK(!ytm_auth_headers(&a, 1700000000L, headers, sizeof(headers)));
	CHECK(headers[0] == '\0');

	// A buffer too small is a failure, not a truncated header.
	CHECK(ytm_auth_from_cookie("SID=x; __Secure-3PAPISID=ABC", &a, why, sizeof(why)));
	CHECK(!ytm_auth_headers(&a, 1700000000L, headers, 16));

	// browser.json (ytmusicapi's export): only Cookie matters.
	char *p = write_tmp("{\"Accept\":\"*/*\",\"Cookie\":\"SID=x; __Secure-3PAPISID=JSON\","
						"\"Authorization\":\"SAPISIDHASH 1_ignored\"}");
	CHECK(ytm_auth_read_file(p, &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "JSON") == 0);
	remove(p);

	// A plain text file, as saved from a terminal.
	p = write_tmp("SID=x; __Secure-3PAPISID=TEXT\n");
	CHECK(ytm_auth_read_file(p, &a, why, sizeof(why)));
	CHECK(strcmp(a.sapisid, "TEXT") == 0);
	remove(p);

	// JSON with no cookie field.
	p = write_tmp("{\"Accept\":\"*/*\"}");
	CHECK(!ytm_auth_read_file(p, &a, why, sizeof(why)));
	CHECK(why[0] != '\0');
	remove(p);

	// A missing file.
	CHECK(!ytm_auth_read_file(".ytm_auth_test_does_not_exist", &a, why, sizeof(why)));
	CHECK(why[0] != '\0');

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_ytm_auth: ok\n");
	return 0;
}
