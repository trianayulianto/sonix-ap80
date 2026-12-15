#include "ytm_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/system/core/json.h"
#include "src/system/core/lang.h"
#include "src/system/net/http.h"
#include "streamkeys.h"

#define DEVICE_URL "https://oauth2.googleapis.com/device/code"
#define TOKEN_URL "https://oauth2.googleapis.com/token"
#define SCOPE "https://www.googleapis.com/auth/youtube"

bool ytm_can_sign_in(void) {
	return streamkeys_youtube_client_id() && streamkeys_youtube_client_secret();
}

// Never follow a redirect with the form body. Errors are mapped locally, not
// copied from a server-provided error_description into the UI or log.
static bool post(const char *url, const char *body, char **text, json_doc_t *doc, int *status) {
	http_req_t req = {.method = "POST", .body = body, .want_error_body = true,
					  .allow_empty_body = true, .no_redirect = true};
	size_t len;
	*text = NULL;
	if (http_request(url, &req, text, &len, 65536, 20, status) && *text && json_parse(*text, doc)) {
		return true;
	}
	free(*text);
	return false;
}

static bool field(const json_doc_t *doc, const char *key, char *out, size_t size) {
	int tok = json_get(doc, json_root(doc), key);
	return tok >= 0 && (size_t)(doc->toks[tok].end - doc->toks[tok].start) < size &&
		   json_str(doc, tok, out, size) && out[0] && !strpbrk(out, "\r\n");
}

bool ytm_oauth_begin(ytm_login_t *code) {
	if (!ytm_can_sign_in()) {
		ytm_set_error("%s", tr("ytm_no_oauth_keys"));
		return false;
	}
	char form[768], id[384], scope[256];
	http_url_encode(streamkeys_youtube_client_id(), id, sizeof(id));
	http_url_encode(SCOPE, scope, sizeof(scope));
	snprintf(form, sizeof(form), "client_id=%s&scope=%s", id, scope);
	char *text;
	json_doc_t doc;
	int status;
	if (!post(DEVICE_URL, form, &text, &doc, &status)) {
		ytm_set_error("%s", tr("ytm_cannot_reach_ytm"));
		return false;
	}
	bool ok = status == 200 && field(&doc, "user_code", code->user_code, sizeof(code->user_code)) &&
			  field(&doc, "device_code", code->device_code, sizeof(code->device_code));
	if (!field(&doc, "verification_url", code->verification_url, sizeof(code->verification_url)) &&
		!field(&doc, "verification_uri", code->verification_url, sizeof(code->verification_url))) {
		snprintf(code->verification_url, sizeof(code->verification_url), "https://www.google.com/device");
	}
	code->interval_secs = (int)json_obj_long(&doc, json_root(&doc), "interval", 5);
	code->expires_secs = (int)json_obj_long(&doc, json_root(&doc), "expires_in", 1800);
	json_free(&doc);
	free(text);
	if (!ok || code->interval_secs <= 0 || code->expires_secs <= 0) {
		ytm_set_error("%s", tr("ytm_sign_in_failed"));
		return false;
	}
	return true;
}

// Both grants use the same application credentials and token response. A
// refresh may omit refresh_token; initial authorization must include it.
static bool exchange(const char *value, bool refresh, ytm_oauth_token_t *token, char error[64], int *status) {
	char id[384], secret[768], encoded[3 * YTM_REFRESH_MAX];
	char form[sizeof(id) + sizeof(secret) + sizeof(encoded) + 160];
	http_url_encode(streamkeys_youtube_client_id(), id, sizeof(id));
	http_url_encode(streamkeys_youtube_client_secret(), secret, sizeof(secret));
	http_url_encode(value, encoded, sizeof(encoded));
	snprintf(form, sizeof(form), "client_id=%s&client_secret=%s&%s=%s&grant_type=%s", id, secret,
			 refresh ? "refresh_token" : "device_code", encoded,
			 refresh ? "refresh_token" : "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code");
	char *text;
	json_doc_t doc;
	if (!post(TOKEN_URL, form, &text, &doc, status)) {
		return false;
	}
	int root = json_root(&doc);
	json_obj_str(&doc, root, "error", error, 64);
	long lifetime = json_obj_long(&doc, root, "expires_in", 3600);
	bool ok = *status == 200 && !error[0] && lifetime > 0 && lifetime <= 86400 &&
			  field(&doc, "access_token", token->access, sizeof(token->access));
	if (ok && (!refresh || json_get(&doc, root, "refresh_token") >= 0)) {
		ok = field(&doc, "refresh_token", token->refresh, sizeof(token->refresh));
	}
	if (ok) {
		token->expires_at = (long)time(NULL) + lifetime;
	}
	json_free(&doc);
	free(text);
	return ok;
}

ytm_login_state_t ytm_oauth_poll(ytm_login_t *code, ytm_oauth_token_t *token, const char **error) {
	char why[64] = "";
	int status = 0;
	if (exchange(code->device_code, false, token, why, &status)) {
		return YTM_LOGIN_OK;
	}
	if (!status || status >= 500 || !strcmp(why, "authorization_pending")) {
		return YTM_LOGIN_PENDING;
	}
	if (!strcmp(why, "slow_down")) {
		code->interval_secs += 5;
		return YTM_LOGIN_PENDING;
	}
	if (!strcmp(why, "expired_token")) {
		return YTM_LOGIN_EXPIRED;
	}
	*error = tr("ytm_sign_in_failed");
	return YTM_LOGIN_ERROR;
}

ytm_refresh_t ytm_oauth_refresh(const char *refresh, ytm_oauth_token_t *token, const char **error) {
	char why[64] = "";
	int status = 0;
	if (exchange(refresh, true, token, why, &status)) {
		return YTM_REFRESH_OK;
	}
	if ((status == 400 || status == 401) && !strcmp(why, "invalid_grant")) {
		*error = tr("ytm_login_rejected");
		return YTM_REFRESH_REVOKED;
	}
	*error = tr(!status || status >= 500 ? "ytm_cannot_reach_ytm" : "ytm_sign_in_failed");
	return YTM_REFRESH_FAILED;
}
