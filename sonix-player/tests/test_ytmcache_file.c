// Script the last range of a prebuffered file. The raw fallback makes the
// bytes reaching the writer observable without needing an encoded fixture.
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/streaming/ytmcache_internal.h"

static unsigned generation;
static int calls;
static enum { RECOVER, EXHAUST, DENIED, CANCEL } scenario;

unsigned ytmcache_current_generation(void) { return generation; }
void ytmcache_set_error(const char *what) { (void)what; }
const char *tr(const char *key) { return key; }
const char *http_last_error(void) { return NULL; }

bool http_request(const char *url, const http_req_t *req, char **out, size_t *len, size_t limit, int timeout,
				  int *status) {
	(void)url;
	(void)timeout;
	assert(limit >= 4 && req->op && !http_op_cancelled(req->op));
	assert(strstr(req->extra_headers, "Range: bytes=4-7\r\n"));
	assert(*out == NULL && *len == 0);
	calls++;
	assert(calls <= 3);
	if (scenario == DENIED || scenario == EXHAUST || (scenario == RECOVER && calls == 1)) {
		*status = scenario == DENIED ? 403 : 503;
		return false;
	}
	if (scenario == CANCEL) {
		// A late success after Next must not be committed to the old file.
		generation++;
		ytmcache_cancel_range();
	}
	*status = 206;
	*out = strdup(calls == 2 ? "xx" : "tail");
	*len = strlen(*out);
	return true;
}

static void check(int expected_calls, bool success) {
	calls = 0;
	download_t d = {.file_mode = 2, .generation = generation, .input_total = 8, .input_done = 4, .done = 4};
	d.f = tmpfile();
	assert(d.f && fwrite("head", 1, 4, d.f) == 4);
	bool finished;
	assert(ytmcache_pump_file(&d, 0, &finished) == success);
	assert(finished == success && calls == expected_calls);
	assert(d.input_done == (success ? 8 : 4) && d.done == d.input_done);
	rewind(d.f);
	char actual[10] = {0};
	assert(fread(actual, 1, sizeof(actual), d.f) == (size_t)d.done);
	assert(!strcmp(actual, success ? "headtail" : "head"));
	fclose(d.f);
}

int main(void) {
	scenario = CANCEL;
	check(1, false);
	scenario = RECOVER;
	check(3, true);
	scenario = EXHAUST;
	check(3, false);
	scenario = DENIED;
	check(1, false);
	puts("ytmcache file: OK");
	return 0;
}
